# MicroNet Small keyword model (vendored)

`kws_micronet_s.tflite` from ARM ML-Zoo, models/keyword_spotting/micronet_small/tflite_int8
(Apache-2.0; SHA-1 d13a25dbe34a0f2758879b9d3e7c7bad94c68ec7, 114 512 bytes).
MicroNets paper: https://arxiv.org/abs/2010.11267. Accuracy 95.3 % (Speech Commands test set).

- Input `input` 1x49x10x1 int8: MFCC, 40 ms frame / 20 ms stride, 40 mel (20-4000 Hz, HTK),
  10 coefficients, quantised with the input tensor's scale / zero point.
- Output `Identity` 1x12 int8 logits in **alphabetical** order: down, go, left, no, off, on,
  right, stop, up, yes, _silence_, _unknown_ (ARM ML evaluation kit
  resources/kws/labels/micronet_kws_labels.txt). The ML-Zoo README's pointer to the ML-KWS
  labels.txt is wrong for this model. `kwd_tflm.cc` reorders to the ML-KWS order.
- Ops: CONV_2D, DEPTHWISE_CONV_2D, AVERAGE_POOL_2D, RELU6, RESHAPE.

`kws_model_data.c` is generated: `python tools/tflite_to_c.py App/Model/micronet_s/kws_micronet_s.tflite App/Model/micronet_s/kws_model_data.c kws_model`.
Test vectors in tests/ref/micronet come from the same ML-Zoo directory (testing_input / testing_output).
