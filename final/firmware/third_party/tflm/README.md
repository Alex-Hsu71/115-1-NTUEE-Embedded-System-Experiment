# TensorFlow Lite for Microcontrollers (vendored)

Source: tensorflow/tflite-micro-arduino-examples, commit 7948b85 (2023-12-22), `src/` tree
(pre-generated TFLM sources with the CMSIS-NN optimized kernels). Apache-2.0, see LICENSE
and the LICENSE files under third_party/.

Copied: `src/tensorflow`, `src/third_party/{flatbuffers,gemmlowp,ruy,cmsis_nn}` and
`src/third_party/cmsis/CMSIS/Core/Include` (CMSIS-NN includes it by that path).
Removed: `tensorflow/lite/experimental` (microfrontend, unused) and
`tensorflow/lite/micro/system_setup.cpp` (Arduino serial). `DebugLog()` is provided by
`App/Src/kwd_tflm.cc`. Built as a separate static library (own include paths) so the
new CMSIS-NN headers never mix with the legacy ones in Drivers/CMSIS/NN.

Patched: `tensorflow/lite/micro/micro_time.cpp` no longer uses the Arduino
`peripherals/utility.h`; `GetCurrentTimeTicks()` returns 0 (TFLM profiling unused).
