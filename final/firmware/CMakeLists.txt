cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME firmware)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
    ${CMAKE_CURRENT_SOURCE_DIR}/Drivers/CMSIS/DSP/Lib/GCC
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    App/Src/app.c
    App/Src/perf.c
    App/Src/doa.c
    App/Src/doa_synth.c
    App/Src/stats.c
    App/Src/audio_capture.c
    App/Src/decim.c
    App/Src/mfcc.c
    App/Src/features.c
    App/Src/fusion.c
    App/Src/uart_cmd.c
    App/Src/ble_payload.c
    App/Src/ble_app.c
    App/Src/imu.c
    App/Src/tilt.c
    App/Src/link.c
    App/BLE/bnrg_hci.c
    App/BLE/ble_core/bluenrg_gap_aci.c
    App/BLE/ble_core/bluenrg_gatt_aci.c
    App/BLE/ble_core/bluenrg_hal_aci.c
    App/BLE/ble_core/osal.c
    Drivers/STM32L4xx_HAL_Driver/Src/stm32l4xx_hal_spi.c
    Drivers/STM32L4xx_HAL_Driver/Src/stm32l4xx_hal_spi_ex.c
    Drivers/STM32L4xx_HAL_Driver/Src/stm32l4xx_hal_dfsdm.c
    Drivers/STM32L4xx_HAL_Driver/Src/stm32l4xx_hal_dfsdm_ex.c
)

# Board role (spec 2026-11-27-dual-board-360-doa-design.md): A = BLE + KWD +
# fusion, B = DOA streamer on UART4 (no BLE, no KWD).
set(BOARD_ROLE "A" CACHE STRING "A = BLE + fusion, B = DOA streamer")
set_property(CACHE BOARD_ROLE PROPERTY STRINGS A B)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE BOARD_ROLE_B=$<STREQUAL:${BOARD_ROLE},B>)

# Keyword detector: the DS-CNN model (default), MicroNet on TFLite Micro, or
# the resource-budget stub.
set(KWD_MODEL "dscnn" CACHE STRING "Keyword detector: dscnn, tflm or stub")
set_property(CACHE KWD_MODEL PROPERTY STRINGS dscnn tflm stub)
if(KWD_MODEL STREQUAL "stub")
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE App/Src/kwd_stub.c)
elseif(KWD_MODEL STREQUAL "dscnn")
    # Legacy CMSIS-NN q7 kernels used by the DS-CNN.
    set(NN_DIR Drivers/CMSIS/NN/Source)
    set(CMSIS_NN_SRC
        ${NN_DIR}/ConvolutionFunctions/arm_convolve_HWC_q7_basic_nonsquare.c
        ${NN_DIR}/ConvolutionFunctions/arm_depthwise_separable_conv_HWC_q7_nonsquare.c
        ${NN_DIR}/ConvolutionFunctions/arm_convolve_1x1_HWC_q7_fast_nonsquare.c
        ${NN_DIR}/ConvolutionFunctions/arm_nn_mat_mult_kernel_q7_q15.c
        ${NN_DIR}/ConvolutionFunctions/arm_nn_mat_mult_kernel_q7_q15_reordered.c
        ${NN_DIR}/ActivationFunctions/arm_relu_q7.c
        ${NN_DIR}/FullyConnectedFunctions/arm_fully_connected_q7.c
        ${NN_DIR}/SoftmaxFunctions/arm_softmax_q7.c
        ${NN_DIR}/NNSupportFunctions/arm_q7_to_q15_no_shift.c
        ${NN_DIR}/NNSupportFunctions/arm_q7_to_q15_reordered_no_shift.c)
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE
        App/Src/kwd_dscnn.c
        App/Model/ds_cnn/arm_avepool_q7_HWC_nonsquare.c
        ${CMSIS_NN_SRC})
    target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE App/Model/ds_cnn Drivers/CMSIS/NN/Include)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE KWD_MODEL_DSCNN=1)
    # The __SIMD32 pointer casts in these kernels break strict aliasing.
    # -O3 for the inference hot path (the rest of the image stays -Os).
    set_source_files_properties(${CMSIS_NN_SRC} App/Model/ds_cnn/arm_avepool_q7_HWC_nonsquare.c
        PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing;$<$<CONFIG:Release>:-O3>")
    set_source_files_properties(App/Src/kwd_dscnn.c
        PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>")
elseif(KWD_MODEL STREQUAL "tflm")
    # TensorFlow Lite Micro + new CMSIS-NN (s8) as its own library: its
    # CMSIS-NN headers share names with the legacy ones and must not mix.
    enable_language(CXX)
    set(TFLM ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tflm)
    file(GLOB_RECURSE TFLM_CPP ${TFLM}/tensorflow/*.cpp)
    file(GLOB_RECURSE TFLM_NN_C ${TFLM}/third_party/cmsis_nn/Source/*.c)
    add_library(tflm STATIC ${TFLM_CPP} ${TFLM_NN_C})
    target_include_directories(tflm PUBLIC ${TFLM} ${TFLM}/third_party/flatbuffers/include
        ${TFLM}/third_party/gemmlowp ${TFLM}/third_party/ruy ${TFLM}/third_party/cmsis_nn
        ${TFLM}/third_party/cmsis_nn/Include)
    target_compile_definitions(tflm PUBLIC TF_LITE_STATIC_MEMORY
        ARDUINO CMSIS_NN)
    target_compile_options(tflm PRIVATE -w $<$<CONFIG:Release>:-O3>
        $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17 -include cstdint>)
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE App/Src/kwd_tflm.cc App/Model/micronet_s/kws_model_data.c)
    set_source_files_properties(App/Src/kwd_tflm.cc PROPERTIES COMPILE_OPTIONS "-std=gnu++17;-include;cstdint")
    target_link_libraries(${CMAKE_PROJECT_NAME} tflm)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE KWD_MODEL_TFLM=1)
else()
    message(FATAL_ERROR "KWD_MODEL must be dscnn, tflm or stub")
endif()
message(STATUS "KWD_MODEL = ${KWD_MODEL}")

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    App/Inc
    App/BLE
    App/BLE/ble_core
    App/BLE/shim
    Drivers/CMSIS/DSP/Include
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
    ARM_MATH_CM4
    BLUENRG_MS=1
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# HAL modules driven by App code (not enabled in CubeMX, so regeneration keeps them)
target_compile_definitions(stm32cubemx INTERFACE HAL_DFSDM_MODULE_ENABLED HAL_SPI_MODULE_ENABLED)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
    arm_cortexM4lf_math
)
