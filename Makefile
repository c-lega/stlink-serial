# Makefile for stlink-serial
#
# NOTE: this builds the APPLICATION only, as a plain-CLI convenience. The
# DFU bootloader and the combined image are built by CMake - see build.sh
# or `cmake -B build`. CMake is the supported path and the one the VS Code
# STM32 extension drives.
#
# Requires the ARM GNU toolchain (arm-none-eabi-gcc) on PATH, plus the
# STM32CubeF1 package for the HAL and USB device middleware.
#
#   make                 build the application
#   make flash           flash the application via a second ST-Link
#   make clean
#
# If the Cube package lives elsewhere, override CUBE_PATH:
#   make CUBE_PATH=/path/to/STM32Cube_FW_F1_Vx.y.z

TARGET = stlink-serial

DEBUG   = 1
OPT     = -Og

BUILD_DIR = build

# ---------------------------------------------------------------------------
# STM32CubeF1 location. Adjust or override on the command line.
# ---------------------------------------------------------------------------
CUBE_PATH ?= Drivers

HAL_DIR   = $(CUBE_PATH)/STM32F1xx_HAL_Driver
CMSIS_DIR = $(CUBE_PATH)/CMSIS
USB_DIR   = Middlewares/ST/STM32_USB_Device_Library

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
C_SOURCES = \
  Core/Src/main.c \
  Core/Src/soft_uart.c \
  Core/Src/uart_tx.c \
  Core/Src/dfu_trigger.c \
  Core/Src/system_stm32f1xx.c \
  USB_DEVICE/App/usb_device.c \
  USB_DEVICE/App/usbd_desc.c \
  USB_DEVICE/App/usbd_cdc_if.c \
  USB_DEVICE/Target/usbd_conf.c \
  $(USB_DIR)/Core/Src/usbd_core.c \
  $(USB_DIR)/Core/Src/usbd_ctlreq.c \
  $(USB_DIR)/Core/Src/usbd_ioreq.c \
  $(USB_DIR)/Class/CDC/Src/usbd_cdc.c \
  $(HAL_DIR)/Src/stm32f1xx_hal.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_cortex.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_rcc.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_rcc_ex.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_gpio.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_gpio_ex.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_tim.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_tim_ex.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_uart.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_pcd.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_pcd_ex.c \
  $(HAL_DIR)/Src/stm32f1xx_ll_usb.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_flash.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_flash_ex.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_pwr.c \
  $(HAL_DIR)/Src/stm32f1xx_hal_dma.c

ASM_SOURCES = startup_stm32f103xb.s

# ---------------------------------------------------------------------------
# Toolchain
# ---------------------------------------------------------------------------
PREFIX = arm-none-eabi-
CC  = $(PREFIX)gcc
AS  = $(PREFIX)gcc -x assembler-with-cpp
CP  = $(PREFIX)objcopy
SZ  = $(PREFIX)size
HEX = $(CP) -O ihex
BIN = $(CP) -O binary -S

CPU = -mcpu=cortex-m3
MCU = $(CPU) -mthumb

# ---------------------------------------------------------------------------
# Defines / includes
# ---------------------------------------------------------------------------
C_DEFS = \
  -DUSE_HAL_DRIVER \
  -DSTM32F103xB

C_INCLUDES = \
  -ICore/Inc \
  -ICommon/Inc \
  -IUSB_DEVICE/App \
  -IUSB_DEVICE/Target \
  -I$(HAL_DIR)/Inc \
  -I$(HAL_DIR)/Inc/Legacy \
  -I$(CMSIS_DIR)/Device/ST/STM32F1xx/Include \
  -I$(CMSIS_DIR)/Include \
  -I$(USB_DIR)/Core/Inc \
  -I$(USB_DIR)/Class/CDC/Inc

ASFLAGS = $(MCU) $(OPT) -Wall -fdata-sections -ffunction-sections
CFLAGS  = $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -Wall -fdata-sections -ffunction-sections

ifeq ($(DEBUG), 1)
CFLAGS += -g -gdwarf-2
endif

CFLAGS += -MMD -MP -MF"$(@:%.o=%.d)"

# ---------------------------------------------------------------------------
# Link
# ---------------------------------------------------------------------------
LDSCRIPT = STM32F103C8Tx_FLASH.ld
LIBS = -lc -lm -lnosys
LDFLAGS = $(MCU) -specs=nano.specs -T$(LDSCRIPT) $(LIBS) \
          -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref -Wl,--gc-sections

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

OBJECTS  = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

$(BUILD_DIR)/%.o: %.c Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -Wa,-a,-ad,-alms=$(BUILD_DIR)/$(notdir $(<:.c=.lst)) $< -o $@

$(BUILD_DIR)/%.o: %.s Makefile | $(BUILD_DIR)
	$(AS) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) Makefile
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD_DIR)/%.hex: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(HEX) $< $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(BIN) $< $@

$(BUILD_DIR):
	mkdir -p $@

# ---------------------------------------------------------------------------
# Flashing. Requires a SECOND ST-Link wired to the target dongle's SWD pads.
# See README section 4 - this mass-erases the stock ST-Link firmware.
# ---------------------------------------------------------------------------
unlock:
	openocd -f interface/stlink-v2.cfg -f target/stm32f1x.cfg \
	        -c "init" -c "halt" -c "stm32f1x unlock 0" -c "shutdown"
	@echo ""
	@echo "Now POWER CYCLE the target dongle before running 'make flash'."

# The application is linked for 0x08004000, above the DFU bootloader.
# Writing it to 0x08000000 would produce a device that does not start.
flash: all
	openocd -f interface/stlink-v2.cfg -f target/stm32f1x.cfg \
	        -c "program $(BUILD_DIR)/$(TARGET).bin 0x08004000 verify reset exit"

# Once the bootloader is in place, updates need no SWD at all.
flash-dfu: all
	python tools/dfu-trigger.py
	dfu-util -a 0 -s 0x08004000:leave -D $(BUILD_DIR)/$(TARGET).bin

clean:
	-rm -rf $(BUILD_DIR)

-include $(wildcard $(BUILD_DIR)/*.d)

.PHONY: all clean flash flash-dfu unlock
