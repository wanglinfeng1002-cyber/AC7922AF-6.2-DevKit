# Invoke from the repository root with -f firmware/Makefile. Root build.py owns SDK validation and packaging.
.DEFAULT_GOAL := all
ROOT := $(abspath .)
SDK := $(ROOT)/sdk
APP := $(ROOT)/firmware
TARGET := test
PANEL_SOURCES := firmware/lcd_axs15260d.c firmware/touch_axs15260.c
OUT_DIR := $(ROOT)/.build/$(TARGET)
TOOL_DIR ?= $(ROOT)/tools/pi32/bin
BUILD_DIR ?= $(OUT_DIR)/obj
PACK_DIR ?= $(OUT_DIR)/pack
OUT_ELF ?= $(OUT_DIR)/$(TARGET).elf
OBJ_FILE := $(BUILD_DIR)/objects.rsp
MAP_FILE := $(OUT_DIR)/$(TARGET).map

ifneq ($(abspath $(BUILD_DIR))|$(abspath $(PACK_DIR))|$(abspath $(OUT_ELF)),$(OUT_DIR)/obj|$(OUT_DIR)/pack|$(OUT_DIR)/$(TARGET).elf)
$(error 构建产物必须位于 $(OUT_DIR) 下)
endif

ifeq ($(JL_LINUX),1)
CC := /opt/jieli/common/bin/clang
LD := /opt/jieli/pi32v2/bin/lto-wrapper
MKDIR := mkdir -p
else ifeq ($(OS),Windows_NT)
CC := "$(TOOL_DIR)/clang.exe"
LD := "$(TOOL_DIR)/pi32v2-lto-wrapper.exe"
# Python's mkdir accepts drive-qualified paths reliably, unlike the vendor mkdir helper.
MKDIR := python -c "import pathlib,sys; pathlib.Path(sys.argv[1]).mkdir(parents=True, exist_ok=True)"
else
$(error 请在仓库根目录运行 python3 build.py)
endif

CFLAGS := \
	-target pi32v2 \
	-mcpu=r3 \
	-mfprev1 \
	-Wuninitialized \
	-Wno-invalid-noreturn \
	-fno-common \
	-integrated-as \
	-Oz \
	-g \
	-flto \
	-fallow-pointer-null \
	-fprefer-gnu-section \
	-femulated-tls \
	-Wno-shift-negative-value \
	-Wframe-larger-than=2560 \
	-mllvm -pi32v2-large-program=true \
	-fms-extensions \
	-fno-unwind-tables \
	-ffunction-sections \
	-fdata-sections \
	-fmessage-length=0 \


DEFINES := \
	-DSUPPORT_MS_EXTENSIONS \
	-DCONFIG_RELEASE_ENABLE \
	-DCONFIG_CPU_WL83 \
	-DMAX_AUDIO_ADC_CHANNEL_NUM=2 \
	-DCONFIG_UCOS_ENABLE \
	-DCONFIG_THREAD_ENABLE \
	-D__GCC_PI32V2__ \
	-DCONFIG_NEW_ECC_ENABLE \
	-DVM_MAX_PAGE_ALIGN_SIZE_CONFIG=64*1024 \
	-DVM_MAX_SECTOR_ALIGN_SIZE_CONFIG=64*1024 \
	-DVM_ITEM_MAX_NUM=256 \
	-D_XOPEN_SOURCE=700 \
	-D_GNU_SOURCE \
	-D__ELF__

SDK_INCLUDE_DIRS := include_lib include_lib/newlib/include include_lib/driver \
    include_lib/driver/device include_lib/driver/cpu/wl83 include_lib/system \
    include_lib/system/generic include_lib/system/os include_lib/update \
    include_lib/utils include_lib/utils/syscfg include_lib/utils/event include_lib/btctrler \
    include_lib/btctrler/port/wl83 apps apps/common/include \
    apps/common/system apps/common/system/perf_counter apps/common/lcd/include \
    apps/common/dma2d_gpu apps/common/video
INCLUDES := -I$(APP) $(addprefix -I$(SDK)/,$(SDK_INCLUDE_DIRS))

SOURCE_PATHS := firmware/app_main.c firmware/board.c $(PANEL_SOURCES) \
    firmware/sgm41542s.c \
    sdk/cpu/wl83/setup.c sdk/cpu/wl83/adc_api.c sdk/cpu/wl83/debug.c sdk/cpu/wl83/debug_exception.c \
    sdk/apps/common/config/user_cfg.c sdk/apps/common/config/log_config/lib_driver_config.c \
    sdk/apps/common/config/log_config/lib_power_config.c \
    sdk/apps/common/config/log_config/lib_system_config.c \
    sdk/apps/common/config/log_config/lib_update_config.c sdk/apps/common/config/log_config/lib_ui_config.c \
    sdk/apps/common/debug/debug.c sdk/apps/common/debug/debug_user.c \
    sdk/apps/common/system/init.c sdk/apps/common/system/init_expand.c \
    sdk/apps/common/system/mem_mmu.c sdk/apps/common/system/version.c \
    sdk/apps/common/system/perf_counter/perf_counter.c sdk/apps/common/camera/isp_scenes.c \
    sdk/apps/common/update/update.c sdk/apps/common/dma2d_gpu/dma2d_common_api.c \
    sdk/apps/common/iic/iic.c sdk/apps/common/iic/software_iic.c \
    sdk/apps/common/lcd/lcd_driver/lcd_driver.c sdk/apps/common/lcd/lcd_driver/lcd_scenes.c \
    sdk/include_lib/driver/version.z.S sdk/include_lib/system/version.z.S \
    sdk/include_lib/update/version.z.S sdk/include_lib/utils/version.z.S sdk/lib/utils/version.z.S
OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(SOURCE_PATHS)))

LFLAGS := \
	--plugin-opt=-pi32v2-always-use-itblock=false \
	--plugin-opt=-enable-ipra=true \
	--plugin-opt=-pi32v2-merge-max-offset=4096 \
	--plugin-opt=-pi32v2-enable-simd=true \
	--plugin-opt=mcpu=r3 \
	--plugin-opt=-global-merge-on-const \
	--plugin-opt=-inline-threshold=5 \
	--plugin-opt=-inline-max-allocated-size=32 \
	--plugin-opt=-inline-normal-into-special-section=true \
	--plugin-opt=-dont-used-symbol-list=malloc,free,sprintf,printf,puts,putchar \
	--plugin-opt=-pi32v2-enable-rep-memop \
	--plugin-opt=-emulated-tls \
	--sort-common \
	--plugin-opt=-used-symbol-file=$(BUILD_DIR)/sdk_used_list.used \
	--plugin-opt=-enable-movable-region=true \
	--plugin-opt=-movable-region-section-prefix=.movable.slot. \
	--plugin-opt=-movable-region-stub-section-prefix=.movable.stub. \
	--plugin-opt=-movable-region-prefix=.movable.region. \
	--plugin-opt=-movable-region-stub-prefix=__movable_stub_ \
	--plugin-opt=-movable-region-stub-swi-number=-2 \
	--plugin-opt=-movable-region-map-file-list=$(SDK)/apps/common/movable/funcname.txt \
	--plugin-opt=-movable-region-section-map-file-list=$(BUILD_DIR)/section.txt \
	--plugin-opt=-movable-region-exclude-func-file-list=$(SDK)/apps/common/movable/exclude.txt \
	--plugin-opt=-pi32v2-large-program=true \
	--plugin-opt=-pi32v2-csync-before-rti=true \
	--start-group \
	$(SDK)/cpu/wl83/liba/cpu.a \
	$(SDK)/cpu/wl83/liba/event.a \
	$(SDK)/cpu/wl83/liba/system.a \
	$(SDK)/cpu/wl83/liba/cfg_tool.a \
	$(SDK)/cpu/wl83/liba/fs.a \
	$(SDK)/cpu/wl83/liba/common_lib.a \
	$(SDK)/cpu/wl83/liba/update.a \
	$(SDK)/cpu/wl83/liba/video.a \
	--end-group \
	$(SDK)/include_lib/newlib/pi32v2-lib/libm.a \
	$(SDK)/include_lib/newlib/pi32v2-lib/libc.a \
	$(SDK)/include_lib/newlib/pi32v2-lib/libcompiler_rt.a \
	-T$(BUILD_DIR)/sdk.ld \
	-M=$(MAP_FILE) \
	--plugin-opt=mcpu=r3 \
	--plugin-opt=-mattr=+fprev1 \



LINK_INPUTS := $(BUILD_DIR)/sdk.ld $(BUILD_DIR)/sdk_used_list.used $(BUILD_DIR)/section.txt
PACK_INPUTS := $(PACK_DIR)/isd_config.ini $(PACK_DIR)/isd_config_loader.ini

VERBOSE ?= 0
ifneq ($(VERBOSE),1)
QUIET := @
endif

.PHONY: all build
.SUFFIXES:
.DELETE_ON_ERROR:

all:
	$(QUIET) python "$(ROOT)/build.py" --target $(TARGET) $(if $(filter 1,$(BIST)),--bist) --tool-dir "$(TOOL_DIR)"

build: $(OUT_ELF) $(PACK_INPUTS)

$(OUT_ELF): $(OBJECTS) $(LINK_INPUTS) $(filter %.a,$(LFLAGS)) $(SDK)/apps/common/movable/funcname.txt $(SDK)/apps/common/movable/exclude.txt firmware/Makefile
	$(info +LINK $@)
	$(file >$(OBJ_FILE),$(OBJECTS))
	$(QUIET) $(LD) -o $@ @$(OBJ_FILE) $(LFLAGS)

$(BUILD_DIR)/sdk.ld: $(SDK)/cpu/wl83/sdk_ld.c
$(BUILD_DIR)/sdk_used_list.used: $(SDK)/cpu/wl83/sdk_used_list.c
$(BUILD_DIR)/section.txt: $(SDK)/apps/common/movable/section.c
$(PACK_DIR)/isd_config.ini: $(SDK)/cpu/wl83/tools/isd_config_rule.c
$(PACK_DIR)/isd_config_loader.ini: $(SDK)/cpu/wl83/tools/isd_config_rule_loader.c
$(LINK_INPUTS) $(PACK_INPUTS): firmware/Makefile
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P -MMD -MP -MF $@.d -MT $@ $(firstword $(filter %.c,$^)) -o $@

$(BUILD_DIR)/%.c.o: $(ROOT)/%.c firmware/Makefile
	$(info +CC $<)
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD_DIR)/%.S.o: $(ROOT)/%.S firmware/Makefile
	$(info +AS $<)
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

-include $(addsuffix .d,$(OBJECTS) $(LINK_INPUTS) $(PACK_INPUTS))
