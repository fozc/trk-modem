# Guc kesintisi BIST firmware'i (bootloader'siz, 0x08000000).
# Kullanim (Git Bash, depo kokunden):
#   export PATH="<arm-none-eabi-gcc dizini>:$PATH"
#   make -C test/system/power_cycle/bist
# Cikti: test/system/power_cycle/bist/build/bist.elf

ROOT    := ../../../..
BUILD   ?= build
TARGET  := $(BUILD)/bist.elf
HAL     := $(ROOT)/Drivers/STM32U3xx_HAL_Driver/Src

BIST_SRC := bist_main.c bist_board.c bist_flash.c bist_test.c \
            $(ROOT)/Application/libnvram/nvram.c \
            $(ROOT)/Application/libs/crc32.c \
            $(ROOT)/Application/libs/spi_flash_log.c

VENDOR_SRC := $(ROOT)/Core/Src/system_stm32u3xx.c \
              $(HAL)/stm32u3xx_hal.c \
              $(HAL)/stm32u3xx_hal_cortex.c \
              $(HAL)/stm32u3xx_hal_pwr.c \
              $(HAL)/stm32u3xx_hal_pwr_ex.c \
              $(HAL)/stm32u3xx_hal_rcc.c \
              $(HAL)/stm32u3xx_hal_rcc_ex.c \
              $(HAL)/stm32u3xx_ll_gpio.c \
              $(HAL)/stm32u3xx_ll_lpuart.c \
              $(HAL)/stm32u3xx_ll_rcc.c \
              $(HAL)/stm32u3xx_ll_spi.c \
              $(HAL)/stm32u3xx_ll_usart.c

ASM_SRC := $(ROOT)/Core/Startup/startup_stm32u375vetx.s
LDSCRIPT := $(ROOT)/STM32U375VETX_FLASH.ld

CPU      := -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard
DEFS     := -DSTM32U375xx -DUSE_HAL_DRIVER -DUSE_FULL_LL_DRIVER
INCS     := -I. -I$(ROOT)/Application/libnvram -I$(ROOT)/Application/libs \
            -I$(ROOT)/Core/Inc -I$(ROOT)/Drivers/STM32U3xx_HAL_Driver/Inc \
            -I$(ROOT)/Drivers/CMSIS/Device/ST/STM32U3xx/Include -I$(ROOT)/Drivers/CMSIS/Include
COMMON   := $(CPU) $(DEFS) $(INCS) -Os -g3 -ffunction-sections -fdata-sections
WARN     := -std=c11 -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion -Wformat=2
LDFLAGS  := $(CPU) -T$(LDSCRIPT) --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections \
            -Wl,-Map=$(BUILD)/bist.map

BIST_OBJ   := $(addprefix $(BUILD)/bist/,$(notdir $(BIST_SRC:.c=.o)))
VENDOR_OBJ := $(addprefix $(BUILD)/vendor/,$(notdir $(VENDOR_SRC:.c=.o)))
ASM_OBJ    := $(addprefix $(BUILD)/vendor/,$(notdir $(ASM_SRC:.s=.o)))

vpath %.c $(sort $(dir $(BIST_SRC) $(VENDOR_SRC)))
vpath %.s $(dir $(ASM_SRC))

all: $(TARGET)

$(BUILD)/bist/%.o: %.c | $(BUILD)/bist
	arm-none-eabi-gcc $(COMMON) $(WARN) -c $< -o $@

$(BUILD)/vendor/%.o: %.c | $(BUILD)/vendor
	arm-none-eabi-gcc $(COMMON) -std=gnu11 -c $< -o $@

$(BUILD)/vendor/%.o: %.s | $(BUILD)/vendor
	arm-none-eabi-gcc $(CPU) -x assembler-with-cpp -c $< -o $@

$(TARGET): $(BIST_OBJ) $(VENDOR_OBJ) $(ASM_OBJ)
	arm-none-eabi-gcc $(LDFLAGS) $^ -o $@
	arm-none-eabi-size $@

$(BUILD)/bist $(BUILD)/vendor:
	mkdir -p $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
