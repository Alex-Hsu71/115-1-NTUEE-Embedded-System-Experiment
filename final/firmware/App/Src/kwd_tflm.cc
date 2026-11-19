// Keyword detector on TensorFlow Lite Micro (CMSIS-NN s8 kernels).
// Model: ARM ML-Zoo MicroNet Small (App/Model/micronet_s, Apache-2.0), input
// 1x49x10x1 int8 MFCC, output 1x12 int8 logits in MicroNet's own class order
// (alphabetical, as the ARM ML evaluation kit's micronet_kws_labels.txt);
// kwd_run() reorders the scores to the ML-KWS order the rest of the app uses.
// The interpreter and its tensors live in the KWD arena (SRAM3).
//
// The stub's test hooks (kwd_stub.h) are kept: kwd_stub_trigger() forces the
// next KWD_STUB_HIT_RUNS results to the target class (button / timer fake
// events); kwd_stub_set_cpu_us() is accepted and ignored.
#include <math.h>
#include <new>
#include <string.h>

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_profiler_interface.h"
#include "tensorflow/lite/schema/schema_generated.h"

extern "C" {
#include "app_config.h"
#include "kwd.h"
#include "kwd_stub.h"
#include "kwd_tflm.h"
#include "perf.h"
}

extern "C" const uint8_t kws_model[];
extern "C" const unsigned int kws_model_len;

namespace {

using Resolver = tflite::MicroMutableOpResolver<5>;

alignas(Resolver) uint8_t resolver_mem[sizeof(Resolver)];
alignas(tflite::MicroInterpreter) uint8_t interp_mem[sizeof(tflite::MicroInterpreter)];
tflite::MicroInterpreter *interp = nullptr;
Resolver *resolver = nullptr;

float in_scale = 1.0f, out_scale = 1.0f;
int32_t in_zero_point = 0, out_zero_point = 0;
size_t arena_used = 0;
int model_in_ram = 0;
volatile uint8_t trigger_pending = 0;

// MicroNet output index -> ML-KWS class index (0 silence, 1 unknown, 2 yes, 3 no,
// 4 up, 5 down, 6 left, 7 right, 8 on, 9 off, 10 stop, 11 go).
// MicroNet order: down, go, left, no, off, on, right, stop, up, yes, _silence_, _unknown_.
constexpr int kToMlkws[KWD_N_CLASSES] = { 5, 11, 6, 3, 9, 8, 7, 10, 4, 2, 0, 1 };
int hit_remaining = 0;

// Per-op cycle counts of the last Invoke() (DWT cycle counter).
class OpProfiler : public tflite::MicroProfilerInterface {
 public:
  static constexpr int kMax = 48;
  const char *tag[kMax];
  uint32_t start[kMax], cycles[kMax];
  int n = 0;
  void Reset() { n = 0; }
  uint32_t BeginEvent(const char *t) override
  {
    if (n >= kMax) return kMax;
    tag[n] = t;
    cycles[n] = 0;
    start[n] = perf_cycles();
    return (uint32_t)n++;
  }
  void EndEvent(uint32_t h) override
  {
    if (h < (uint32_t)kMax) cycles[h] = perf_cycles() - start[h];
  }
};
OpProfiler profiler;

void teardown()
{
  if (interp) interp->~MicroInterpreter();
  interp = nullptr;
}

}  // namespace

extern "C" void DebugLog(const char *s)
{
  (void)s;   // TFLM diagnostics are dropped; kwd_init() reports failures by return code
}

extern "C" int kwd_init(uint8_t *arena, size_t arena_bytes)
{
  teardown();
  arena_used = 0;
  trigger_pending = 0;
  hit_remaining = 0;
  if (arena == nullptr || arena_bytes == 0) return -1;

  // With room to spare, run from a RAM copy of the model: the kernels stream
  // weights, and flash (5 wait states at 120 MHz) stalls them.
  const uint8_t *model_data = kws_model;
  size_t copy = (kws_model_len + 15u) & ~(size_t)15u;
  model_in_ram = arena_bytes >= copy + (size_t)KWD_TFLM_MIN_TENSOR_ARENA;
  if (model_in_ram) {
    memcpy(arena, kws_model, kws_model_len);
    model_data = arena;
    arena += copy;
    arena_bytes -= copy;
  }
  const tflite::Model *model = tflite::GetModel(model_data);
  if (model->version() != TFLITE_SCHEMA_VERSION) return -2;

  if (resolver == nullptr) {
    resolver = new (resolver_mem) Resolver();
    resolver->AddConv2D();
    resolver->AddDepthwiseConv2D();
    resolver->AddAveragePool2D();
    resolver->AddRelu6();
    resolver->AddReshape();
  }

  interp = new (interp_mem) tflite::MicroInterpreter(model, *resolver, arena, arena_bytes,
                                                     nullptr, &profiler);
  if (interp->AllocateTensors() != kTfLiteOk) {
    teardown();
    return -3;
  }

  TfLiteTensor *in = interp->input(0);
  TfLiteTensor *out = interp->output(0);
  if (in->type != kTfLiteInt8 || out->type != kTfLiteInt8 ||
      in->bytes != (size_t)(MFCC_NUM_FRAMES * MFCC_NUM_COEFFS) ||
      out->bytes != (size_t)KWD_N_CLASSES) {
    teardown();
    return -4;
  }
  in_scale = in->params.scale;
  in_zero_point = in->params.zero_point;
  out_scale = out->params.scale;
  out_zero_point = out->params.zero_point;
  arena_used = interp->arena_used_bytes();
  return 0;
}

extern "C" int kwd_input_quant(float *scale, int32_t *zero_point)
{
  if (interp == nullptr) return -1;
  *scale = in_scale;
  *zero_point = in_zero_point;
  return 0;
}

extern "C" int kwd_tflm_run_raw(const int8_t *in, int8_t *out)
{
  if (interp == nullptr) return -1;
  memcpy(interp->input(0)->data.int8, in, (size_t)(MFCC_NUM_FRAMES * MFCC_NUM_COEFFS));
  profiler.Reset();
  if (interp->Invoke() != kTfLiteOk) return -2;
  memcpy(out, interp->output(0)->data.int8, KWD_N_CLASSES);
  return 0;
}

extern "C" int kwd_tflm_profile(const char **tags, uint32_t *cycles, int max)
{
  int n = profiler.n < max ? profiler.n : max;
  for (int i = 0; i < n; i++) {
    tags[i] = profiler.tag[i];
    cycles[i] = profiler.cycles[i];
  }
  return n;
}

extern "C" size_t kwd_tflm_arena_used(void)
{
  return arena_used;
}

extern "C" int kwd_tflm_model_in_ram(void)
{
  return model_in_ram;
}

extern "C" int kwd_run(const int8_t *features, int n_frames, int n_coeffs, int8_t *scores, int n_classes)
{
  if (interp == nullptr || features == nullptr || scores == nullptr) return -1;
  if (n_frames != MFCC_NUM_FRAMES || n_coeffs != MFCC_NUM_COEFFS || n_classes != KWD_N_CLASSES)
    return -1;

  int8_t logits[KWD_N_CLASSES];
  if (kwd_tflm_run_raw(features, logits) != 0) return -1;

  // The model ends in logits: softmax here, scaled to the q7 range (0..127)
  // the fusion thresholds use (same as arm_softmax_q7 output for ML-KWS).
  float x[KWD_N_CLASSES], mx = -1e30f, sum = 0.0f;
  for (int c = 0; c < KWD_N_CLASSES; c++) {
    x[c] = ((float)logits[c] - (float)out_zero_point) * out_scale;
    if (x[c] > mx) mx = x[c];
  }
  for (int c = 0; c < KWD_N_CLASSES; c++) sum += (x[c] = expf(x[c] - mx));
  for (int c = 0; c < KWD_N_CLASSES; c++) {
    float p = x[c] / sum * 128.0f;
    scores[kToMlkws[c]] = (int8_t)(p >= 127.0f ? 127 : (int)(p + 0.5f));
  }

  if (trigger_pending) {
    trigger_pending = 0;
    hit_remaining = KWD_STUB_HIT_RUNS;
  }
  if (hit_remaining > 0) {            // fake event (button / timer)
    hit_remaining--;
    for (int c = 0; c < n_classes; c++) scores[c] = c == KWD_TARGET_CLASS ? 127 : 0;
  }
  return 0;
}

extern "C" void kwd_stub_trigger(void)
{
  trigger_pending = 1;
}

extern "C" void kwd_stub_set_cpu_us(uint32_t cpu_us)
{
  (void)cpu_us;
}
