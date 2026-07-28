# CMake build for stlink-serial
#
# This is the build the STM32 VS Code extension drives
# (stmicroelectronics.stm32cube-ide-build-cmake). The plain Makefile is kept
# alongside it for command-line builds without VS Code.
#
# Vendor code (HAL + USB device library) is not vendored into this repo.
# Point CUBE_FW_PATH at an STM32Cube_FW_F1 package - see README section 3.

cmake_minimum_required(VERSION 3.22)

# Toolchain must be selected before project() so the compiler test uses it.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

# Skip the host-style compiler check: a bare-metal cross compiler cannot link
# a test executable without our linker script.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Default to the bare names, which work when the toolchain is on PATH.
# build.sh instead passes absolute paths on the command line, so only fill
# these in when the caller has not already chosen.
if(NOT CMAKE_C_COMPILER)
    set(CMAKE_C_COMPILER arm-none-eabi-gcc)
endif()
if(NOT CMAKE_ASM_COMPILER)
    set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
endif()
if(NOT CMAKE_OBJCOPY)
    set(CMAKE_OBJCOPY arm-none-eabi-objcopy)
endif()
if(NOT CMAKE_SIZE)
    set(CMAKE_SIZE arm-none-eabi-size)
endif()

project(stlink-serial C ASM)

# ---------------------------------------------------------------------------
# STM32Cube F1 firmware package location.
# Override with: -DCUBE_FW_PATH=/path/to/STM32Cube_FW_F1_Vx.y.z
# ---------------------------------------------------------------------------
set(CUBE_FW_PATH "$ENV{USERPROFILE}/STM32Cube/Repository/STM32Cube_FW_F1_V1.8.7"
    CACHE PATH
    "Root of the STM32Cube_FW_F1 package (contains Drivers/ and Middlewares/)")

set(HAL_DIR   "${CUBE_FW_PATH}/Drivers/STM32F1xx_HAL_Driver")
set(CMSIS_DIR "${CUBE_FW_PATH}/Drivers/CMSIS")
set(USB_DIR   "${CUBE_FW_PATH}/Middlewares/ST/STM32_USB_Device_Library")

if(NOT EXISTS "${HAL_DIR}/Src/stm32f1xx_hal.c")
    message(FATAL_ERROR
        "STM32Cube F1 HAL not found under ${HAL_DIR}.\n"
        "Install the STM32Cube_FW_F1 package and re-run with "
        "-DCUBE_FW_PATH=<path to STM32Cube_FW_F1_Vx.y.z>. "
        "See README section 3.")
endif()

# ---------------------------------------------------------------------------
# Target flags
# ---------------------------------------------------------------------------
set(MCU_FLAGS -mcpu=cortex-m3 -mthumb)

add_compile_definitions(USE_HAL_DRIVER STM32F103xB)

add_compile_options(
    ${MCU_FLAGS}
    -Wall -Wextra
    -fdata-sections -ffunction-sections
    $<$<CONFIG:Debug>:-Og>
    $<$<CONFIG:Debug>:-g3>
    $<$<CONFIG:Release>:-Os>
)

# Include paths common to both images. Class-specific and per-image paths
# are added per target below, because the two builds use different
# stm32f1xx_hal_conf.h and usbd_conf.h files.
set(COMMON_INCLUDES
    Common/Inc
    ${HAL_DIR}/Inc
    ${HAL_DIR}/Inc/Legacy
    ${CMSIS_DIR}/Device/ST/STM32F1xx/Include
    ${CMSIS_DIR}/Include
    ${USB_DIR}/Core/Inc
)

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
set(APP_SOURCES
    Core/Src/main.c
    Core/Src/soft_uart.c
    Core/Src/uart_tx.c
    Core/Src/dfu_trigger.c
    Core/Src/status_led.c
    Core/Src/system_stm32f1xx.c
    USB_DEVICE/App/usb_device.c
    USB_DEVICE/App/usbd_desc.c
    USB_DEVICE/App/usbd_cdc_if.c
    USB_DEVICE/Target/usbd_conf.c
    startup_stm32f103xb.s
)

set(BOOT_SOURCES
    Bootloader/Src/main.c
    Bootloader/Src/usb_device.c
    Bootloader/Src/usbd_desc.c
    Bootloader/Src/usbd_dfu_flash.c
    Core/Src/system_stm32f1xx.c
    USB_DEVICE/Target/usbd_conf.c
    startup_stm32f103xb.s
)

# USB device core, shared by both images.
set(USB_CORE_SOURCES
    ${USB_DIR}/Core/Src/usbd_core.c
    ${USB_DIR}/Core/Src/usbd_ctlreq.c
    ${USB_DIR}/Core/Src/usbd_ioreq.c
)

set(VENDOR_SOURCES
    ${HAL_DIR}/Src/stm32f1xx_hal.c
    ${HAL_DIR}/Src/stm32f1xx_hal_cortex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_rcc.c
    ${HAL_DIR}/Src/stm32f1xx_hal_rcc_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_gpio.c
    ${HAL_DIR}/Src/stm32f1xx_hal_gpio_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_tim.c
    ${HAL_DIR}/Src/stm32f1xx_hal_tim_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_uart.c
    ${HAL_DIR}/Src/stm32f1xx_hal_pcd.c
    ${HAL_DIR}/Src/stm32f1xx_hal_pcd_ex.c
    ${HAL_DIR}/Src/stm32f1xx_ll_usb.c
    ${HAL_DIR}/Src/stm32f1xx_hal_flash.c
    ${HAL_DIR}/Src/stm32f1xx_hal_flash_ex.c
    ${HAL_DIR}/Src/stm32f1xx_hal_pwr.c
    ${HAL_DIR}/Src/stm32f1xx_hal_dma.c
)

# Vendor code is not ours to fix; keep its warnings out of our build output.
set_source_files_properties(${VENDOR_SOURCES} ${USB_CORE_SOURCES}
                            ${USB_DIR}/Class/CDC/Src/usbd_cdc.c
                            ${USB_DIR}/Class/DFU/Src/usbd_dfu.c
                            PROPERTIES COMPILE_OPTIONS "-w")

set(LD_APP  "${CMAKE_SOURCE_DIR}/STM32F103C8Tx_FLASH.ld")
set(LD_BOOT "${CMAKE_SOURCE_DIR}/STM32F103C8Tx_BOOT.ld")

# Common link options. Each image adds its own script and map file.
set(COMMON_LINK_OPTIONS
    ${MCU_FLAGS}
    --specs=nano.specs
    --specs=nosys.specs
    -Wl,--gc-sections
    -Wl,--print-memory-usage
)

# ---------------------------------------------------------------------------
# Application - runs from 0x08004000
# ---------------------------------------------------------------------------
add_executable(app.elf
    ${APP_SOURCES}
    ${USB_CORE_SOURCES}
    ${USB_DIR}/Class/CDC/Src/usbd_cdc.c
    ${VENDOR_SOURCES}
)

target_include_directories(app.elf PRIVATE
    Core/Inc
    USB_DEVICE/App
    USB_DEVICE/Target
    ${USB_DIR}/Class/CDC/Inc
    ${COMMON_INCLUDES}
)

target_link_options(app.elf PRIVATE
    ${COMMON_LINK_OPTIONS}
    -T${LD_APP}
    -Wl,-Map=app.map,--cref
)

set_target_properties(app.elf PROPERTIES LINK_DEPENDS ${LD_APP})

add_custom_command(TARGET app.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:app.elf> app.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:app.elf> app.bin
    COMMENT "Generating app.hex and app.bin"
)

# ---------------------------------------------------------------------------
# Bootloader - runs from 0x08000000
# ---------------------------------------------------------------------------
add_executable(boot.elf
    ${BOOT_SOURCES}
    ${USB_CORE_SOURCES}
    ${USB_DIR}/Class/DFU/Src/usbd_dfu.c
    ${VENDOR_SOURCES}
)

# DFU_BOOTLOADER selects the control-endpoint-only PMA layout in the shared
# usbd_conf.c, and lets shared code tell the two images apart.
target_compile_definitions(boot.elf PRIVATE DFU_BOOTLOADER)

# Size, not speed: the bootloader has 16 KB and runs once per boot. This
# has to come after the global flags so it wins over the build type's -O3.
target_compile_options(boot.elf PRIVATE -Os)

# Bootloader headers must come first: it has its own stm32f1xx_hal_conf.h
# and usbd_conf.h that must win over the application's.
target_include_directories(boot.elf BEFORE PRIVATE
    Bootloader/Inc
)
target_include_directories(boot.elf PRIVATE
    USB_DEVICE/Target
    ${USB_DIR}/Class/DFU/Inc
    ${COMMON_INCLUDES}
)

target_link_options(boot.elf PRIVATE
    ${COMMON_LINK_OPTIONS}
    -T${LD_BOOT}
    -Wl,-Map=boot.map,--cref
)

set_target_properties(boot.elf PROPERTIES LINK_DEPENDS ${LD_BOOT})

add_custom_command(TARGET boot.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:boot.elf> boot.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:boot.elf> boot.bin
    COMMENT "Generating boot.hex and boot.bin"
)

# ---------------------------------------------------------------------------
# Combined image - bootloader + application in one file, for the initial
# SWD flash. Padded so the application lands exactly at 0x08004000.
# ---------------------------------------------------------------------------
add_custom_target(combined ALL
    COMMAND ${CMAKE_COMMAND}
            -DBOOT_BIN=$<TARGET_FILE_DIR:boot.elf>/boot.bin
            -DAPP_BIN=$<TARGET_FILE_DIR:app.elf>/app.bin
            -DOUT_BIN=$<TARGET_FILE_DIR:app.elf>/combined.bin
            -DBOOT_SIZE=16384
            -DOBJCOPY=${CMAKE_OBJCOPY}
            -P ${CMAKE_SOURCE_DIR}/cmake/combine.cmake
    DEPENDS app.elf boot.elf
    COMMENT "Generating combined.bin (bootloader + application)"
)
