# DS-CNN keyword model (vendored)

From ARM-software/ML-KWS-for-MCU (Apache-2.0, see LICENSE), commit 8151349:

- `ds_cnn_weights.h`  — Deployment/Source/NN/DS_CNN/ds_cnn_weights.h (pretrained DS-CNN, Google Speech Commands, 12 classes)
- `arm_avepool_q7_HWC_nonsquare.c`, `local_NN.h` — Deployment/Source/local_NN/

Classes: 0 silence, 1 unknown, 2 yes, 3 no, 4 up, 5 down, 6 left, 7 right, 8 on, 9 off, 10 stop, 11 go.
The network itself is ported to C in `App/Src/kwd_dscnn.c` (layer parameters from ds_cnn.h).
Retraining for another keyword: replace ds_cnn_weights.h and the shift constants in kwd_dscnn.c.
