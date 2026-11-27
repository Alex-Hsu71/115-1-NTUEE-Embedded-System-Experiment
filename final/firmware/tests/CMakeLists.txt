# Host unit tests for the pure-computation App modules.
# Build:  export PATH=/c/msys64/mingw64/bin:$PATH
#         cmake -S tests -B build-host -G Ninja && cmake --build build-host
#         ctest --test-dir build-host --output-on-failure
cmake_minimum_required(VERSION 3.22)
project(fw_host_tests C CXX)
set(CMAKE_C_STANDARD 11)
enable_testing()

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(DSP ${FW}/Drivers/CMSIS/DSP/Source)

# CMSIS-DSP compiled from source for the host (generic C path).
add_library(cmsisdsp_host STATIC
  ${DSP}/TransformFunctions/arm_rfft_fast_f32.c
  ${DSP}/TransformFunctions/arm_rfft_fast_init_f32.c
  ${DSP}/TransformFunctions/arm_cfft_f32.c
  ${DSP}/TransformFunctions/arm_cfft_radix8_f32.c
  ${DSP}/TransformFunctions/arm_bitreversal2.c
  ${DSP}/FilteringFunctions/arm_fir_decimate_f32.c
  ${DSP}/FilteringFunctions/arm_fir_decimate_init_f32.c
  ${DSP}/CommonTables/arm_common_tables.c
  ${DSP}/CommonTables/arm_const_structs.c
)
target_include_directories(cmsisdsp_host PUBLIC
  ${FW}/Drivers/CMSIS/DSP/Include ${FW}/Drivers/CMSIS/Include)
target_compile_options(cmsisdsp_host PRIVATE -w)

add_library(app_host STATIC
  ${FW}/App/Src/doa.c
  ${FW}/App/Src/doa_synth.c
  ${FW}/App/Src/stats.c
  ${FW}/App/Src/decim.c
  ${FW}/App/Src/mfcc.c
  ${FW}/App/Src/features.c
  ${FW}/App/Src/kwd_stub.c
  ${FW}/App/Src/fusion.c
  ${FW}/App/Src/uart_cmd.c
  ${FW}/App/Src/ble_payload.c
  ${FW}/App/Src/tilt.c
  ${FW}/App/Src/link.c
  fakes/perf_fake.c
)
target_include_directories(app_host PUBLIC ${FW}/App/Inc ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(app_host PUBLIC cmsisdsp_host m)
target_compile_options(app_host PRIVATE -Wall -Wextra)

function(add_host_test name)
  add_executable(${name} ${name}.c)
  target_link_libraries(${name} PRIVATE app_host)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

add_host_test(test_doa)
add_host_test(test_stats)
add_host_test(test_decim)
add_host_test(test_features)
add_host_test(test_kwd_stub)
add_host_test(test_fusion)
add_host_test(test_uart_cmd)
add_host_test(test_ble_payload)
add_host_test(test_tilt)

# MFCC is compared against the ARM ML-KWS reference implementation (C++).
add_executable(test_mfcc test_mfcc.cpp ref/mlkws_mfcc.cpp)
target_include_directories(test_mfcc PRIVATE ref)
# cmsis_gcc.h defines a Cortex-M startup routine unless __PROGRAM_START is set;
# its declarations do not compile as host C++.
target_compile_definitions(test_mfcc PRIVATE __PROGRAM_START=__host_program_start_unused)
target_link_libraries(test_mfcc PRIVATE app_host)
add_test(NAME test_mfcc COMMAND test_mfcc)

# CMSIS-NN (legacy q7 kernels) for the DS-CNN keyword model, generic C path.
set(NN ${FW}/Drivers/CMSIS/NN/Source)
file(GLOB NN_SRC ${NN}/*/*.c)
add_library(cmsisnn_host STATIC ${NN_SRC} ${FW}/App/Model/ds_cnn/arm_avepool_q7_HWC_nonsquare.c)
target_include_directories(cmsisnn_host PUBLIC ${FW}/Drivers/CMSIS/NN/Include ${FW}/App/Model/ds_cnn)
target_link_libraries(cmsisnn_host PUBLIC cmsisdsp_host)
target_compile_options(cmsisnn_host PRIVATE -w)

# DS-CNN C port vs the original ML-KWS C++ network and MFCC.
add_executable(test_kwd_dscnn test_kwd_dscnn.cpp ${FW}/App/Src/kwd_dscnn.c
  ref/mlkws_mfcc.cpp ref/mlkws/ds_cnn.cpp ref/mlkws/nn.cpp)
target_include_directories(test_kwd_dscnn PRIVATE ref ref/mlkws)
target_compile_definitions(test_kwd_dscnn PRIVATE __PROGRAM_START=__host_program_start_unused)
target_link_libraries(test_kwd_dscnn PRIVATE cmsisnn_host app_host)
add_test(NAME test_kwd_dscnn COMMAND test_kwd_dscnn)

# TensorFlow Lite Micro (vendored Arduino tree, CMSIS-NN s8 kernels in their
# portable C form) for the MicroNet keyword model.
set(TFLM ${FW}/third_party/tflm)
file(GLOB_RECURSE TFLM_CPP ${TFLM}/tensorflow/*.cpp)
file(GLOB_RECURSE TFLM_NN_C ${TFLM}/third_party/cmsis_nn/Source/*.c)
add_library(tflm_host STATIC ${TFLM_CPP} ${TFLM_NN_C})
target_include_directories(tflm_host PUBLIC ${TFLM} ${TFLM}/third_party/flatbuffers/include
  ${TFLM}/third_party/gemmlowp ${TFLM}/third_party/ruy ${TFLM}/third_party/cmsis_nn
  ${TFLM}/third_party/cmsis_nn/Include)
target_compile_definitions(tflm_host PUBLIC TF_LITE_STATIC_MEMORY
  ARDUINO CMSIS_NN)
target_compile_options(tflm_host PRIVATE -w $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17 -fno-rtti -fno-exceptions -include cstdint>)

add_executable(test_kwd_tflm test_kwd_tflm.cpp ${FW}/App/Src/kwd_tflm.cc
  ${FW}/App/Model/micronet_s/kws_model_data.c)
target_include_directories(test_kwd_tflm PRIVATE ref/mlkws ref/micronet)
target_compile_options(test_kwd_tflm PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17 -fno-rtti -fno-exceptions -include cstdint>)
target_link_libraries(test_kwd_tflm PRIVATE tflm_host app_host)
add_test(NAME test_kwd_tflm COMMAND test_kwd_tflm)
add_host_test(test_link)
