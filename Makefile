# Makefile - tinysoc-os
#   make check              compile every source file
#   make images             build every image (shell, demos, tests) as ELF/BIN/HEX
#   make size               print image sizes
#   make sim                build the Verilator model of the SoC (RTL comes from $(SOC_DIR))
#   make run IMG=t_sched    run one image in simulation
#   make regress            run every test image
#   make help
# Every recipe is on ONE line after ';' so the file survives editors that replace tabs with spaces.

CROSS      ?= riscv64-elf-
PYTHON     ?= python3
SOC_DIR    ?= ../tinysoc-bringup
SIM_CLK_HZ ?= 1843200
MAXC       ?= 60000000
IMG        ?= t_sched
EXP        ?=

CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
OBJDUMP := $(CROSS)objdump
SIZE    := $(CROSS)size

BUILD := build
OBJ   := $(BUILD)/obj
OUT   := $(BUILD)/img

CFLAGS  := -march=rv32i_zicsr -mabi=ilp32 -Os -g -ffreestanding -fno-common \
           -ffunction-sections -fdata-sections -fno-tree-loop-distribute-patterns -mno-relax \
           -Wall -Wextra -MMD -MP -Iinclude -Itests $(EXTRA_CFLAGS)
LDFLAGS := -nostdlib -Wl,-melf32lriscv -Wl,--gc-sections -Wl,--no-warn-rwx-segments -T arch/riscv/link.ld

KSRC_C := $(wildcard arch/riscv/*.c kernel/*.c drivers/*.c lib/*.c)
KSRC_S := $(wildcard arch/riscv/*.S)
KOBJS  := $(patsubst %.c,$(OBJ)/%.o,$(KSRC_C)) $(patsubst %.S,$(OBJ)/%.o,$(KSRC_S))

APP_SRCS   := $(wildcard apps/*.c tests/*.c)
ALL_OBJS   := $(KOBJS) $(patsubst %.c,$(OBJ)/%.o,$(APP_SRCS))
TEST_NAMES := $(basename $(notdir $(wildcard tests/t_*.c)))
DEMO_NAMES := $(basename $(notdir $(wildcard apps/demo_*.c)))
IMAGES     := $(if $(wildcard apps/shell.c),shell) $(DEMO_NAMES) $(TEST_NAMES)

SOC_RTL := $(SOC_DIR)/rtl/pkg/soc_pkg.sv $(SOC_DIR)/rtl/pkg/rv32_pkg.sv \
           $(wildcard $(SOC_DIR)/rtl/core/*.sv) $(wildcard $(SOC_DIR)/rtl/bus/*.sv) \
           $(wildcard $(SOC_DIR)/rtl/mem/*.sv) $(wildcard $(SOC_DIR)/rtl/periph/*.sv) \
           $(wildcard $(SOC_DIR)/rtl/dma/*.sv) $(wildcard $(SOC_DIR)/rtl/iommu/*.sv) \
           $(SOC_DIR)/rtl/soc_top.sv
ROM_HEX := $(SOC_DIR)/build/fw/bootrom.hex
SIM_DIR := $(BUILD)/sim
SIM_EXE := $(SIM_DIR)/Vsoc_top
RAND    := +verilator+rand+reset+2 +verilator+seed+1

.PHONY: all check images size sim rom run vcd regress dump clean help
.SECONDARY:

all: images

# ---------------- compile ----------------
$(OBJ)/%.o: %.c ; @mkdir -p $(dir $@) && $(CC) $(CFLAGS) -c $< -o $@
$(OBJ)/%.o: %.S ; @mkdir -p $(dir $@) && $(CC) $(CFLAGS) -c $< -o $@

check: $(ALL_OBJS) ; @echo "OK: $(words $(ALL_OBJS)) object files compiled"

# ---------------- images ----------------
$(OUT)/shell.elf: $(KOBJS) $(OBJ)/apps/shell.o $(OBJ)/apps/shell_main.o arch/riscv/link.ld ; @mkdir -p $(OUT) && $(CC) $(CFLAGS) $(LDFLAGS) $(KOBJS) $(OBJ)/apps/shell.o $(OBJ)/apps/shell_main.o -o $@
$(OUT)/demo_%.elf: $(KOBJS) $(OBJ)/apps/demo_%.o arch/riscv/link.ld ; @mkdir -p $(OUT) && $(CC) $(CFLAGS) $(LDFLAGS) $(KOBJS) $(OBJ)/apps/demo_$*.o -o $@
$(OUT)/t_%.elf: $(KOBJS) $(OBJ)/tests/ktest.o $(OBJ)/tests/t_%.o arch/riscv/link.ld ; @mkdir -p $(OUT) && $(CC) $(CFLAGS) $(LDFLAGS) $(KOBJS) $(OBJ)/tests/ktest.o $(OBJ)/tests/t_$*.o -o $@
$(OUT)/%.bin: $(OUT)/%.elf ; $(OBJCOPY) -O binary $< $@
$(OUT)/%.hex: $(OUT)/%.bin scripts/bin2hex.py ; $(PYTHON) scripts/bin2hex.py $< $@

images: $(foreach i,$(IMAGES),$(OUT)/$(i).hex)
size: images ; @$(SIZE) $(foreach i,$(IMAGES),$(OUT)/$(i).elf)
dump: ; $(OBJDUMP) -d -M no-aliases $(OUT)/$(IMG).elf

# ---------------- simulation (RTL comes from the tinysoc-bringup repo) ----------------
rom: ; $(MAKE) -C $(SOC_DIR) boot CROSS=$(CROSS)
$(ROM_HEX): ; $(MAKE) -C $(SOC_DIR) boot CROSS=$(CROSS)

sim: $(SIM_EXE)
$(SIM_EXE): $(SOC_RTL) tb/sim_main.cpp ; verilator --cc --exe --build -j 0 --trace -Wno-fatal -Wno-lint -Wno-style -Wno-TIMESCALEMOD --top-module soc_top --x-initial unique --x-assign unique -GCLK_HZ=$(SIM_CLK_HZ) --Mdir $(SIM_DIR) -o Vsoc_top -CFLAGS "-O2" $(SOC_RTL) tb/sim_main.cpp

run: $(SIM_EXE) $(ROM_HEX) $(OUT)/$(IMG).hex ; $(SIM_EXE) +BOOTROM_INIT=$(ROM_HEX) +SRAM_INIT=$(OUT)/$(IMG).hex +boot_mode=1 +max_cycles=$(MAXC) $(if $(EXP),+exp=$(EXP)) $(RAND)
vcd: $(SIM_EXE) $(ROM_HEX) $(OUT)/$(IMG).hex ; $(SIM_EXE) +BOOTROM_INIT=$(ROM_HEX) +SRAM_INIT=$(OUT)/$(IMG).hex +boot_mode=1 +max_cycles=$(MAXC) $(if $(EXP),+exp=$(EXP)) +vcd=$(BUILD)/$(IMG).vcd $(RAND)
regress: $(SIM_EXE) $(ROM_HEX) images ; $(PYTHON) scripts/run_tests.py $(ARGS)

clean: ; rm -rf $(BUILD)

help: ; @printf '%s\n' 'targets:' '  make check              compile every source file' '  make images             build shell, demos and test images' '  make size               image sizes' '  make sim                build the SoC simulator (needs ../tinysoc-bringup)' '  make run IMG=t_sched    run one image' '  make run IMG=shell EXP=scripts/sessions/basic.exp   scripted shell session' '  make vcd IMG=t_sync     run + waveform build/t_sync.vcd' '  make regress ARGS="--seeds 2"   every test image' '  make dump IMG=t_sched   disassemble an image' '  make clean' 'variables: CROSS=riscv64-elf-  SOC_DIR=../tinysoc-bringup'

-include $(ALL_OBJS:.o=.d)
