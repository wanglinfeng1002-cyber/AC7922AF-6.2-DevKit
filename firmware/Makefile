# 杰理 WL83 Windows 工具链，默认使用工程内置工具链与 SDK 链接脚本/库。
TOOL_DIR ?= ./tools/pi32/bin
CC := $(TOOL_DIR)/clang.exe
LD := $(TOOL_DIR)/pi32v2-lto-wrapper.exe
APP_DIR := ../firmware
BUILD := ../.build/wl83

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

INCLUDE_DIRS := $(APP_DIR) include_lib include_lib/newlib/include include_lib/driver \
    include_lib/driver/device include_lib/driver/cpu/wl83 include_lib/system \
    include_lib/system/generic include_lib/system/os include_lib/update \
    include_lib/utils include_lib/utils/syscfg include_lib/utils/event include_lib/btctrler \
    include_lib/btctrler/port/wl83 apps apps/common/include \
    apps/common/system apps/common/system/perf_counter apps/common/lcd/include \
    apps/common/dma2d_gpu
INCLUDES := $(addprefix -I,$(INCLUDE_DIRS))

SOURCES := devkit/app_main.c devkit/board.c devkit/lcd_axs15260d.c devkit/touch_axs15260.c \
    devkit/sgm41542s.c \
    cpu/wl83/setup.c cpu/wl83/adc_api.c cpu/wl83/debug.c cpu/wl83/debug_exception.c \
    apps/common/config/user_cfg.c apps/common/config/log_config/lib_driver_config.c \
    apps/common/config/log_config/lib_power_config.c \
    apps/common/config/log_config/lib_system_config.c \
    apps/common/config/log_config/lib_update_config.c apps/common/config/log_config/lib_ui_config.c \
    apps/common/debug/debug.c apps/common/debug/debug_user.c \
    apps/common/system/init.c apps/common/system/init_expand.c \
    apps/common/system/mem_mmu.c apps/common/system/version.c \
    apps/common/system/perf_counter/perf_counter.c apps/common/camera/isp_scenes.c \
    apps/common/update/update.c apps/common/dma2d_gpu/dma2d_common_api.c \
    apps/common/iic/iic.c apps/common/iic/software_iic.c \
    apps/common/lcd/lcd_driver/lcd_driver.c apps/common/lcd/lcd_driver/lcd_scenes.c \
    include_lib/driver/version.z.S include_lib/system/version.z.S \
    include_lib/update/version.z.S include_lib/utils/version.z.S lib/utils/version.z.S
OBJECTS := $(addprefix $(BUILD)/obj/,$(addsuffix .o,$(SOURCES)))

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
	--plugin-opt=-used-symbol-file=$(BUILD)/sdk_used_list.used \
	--plugin-opt=-enable-movable-region=true \
	--plugin-opt=-movable-region-section-prefix=.movable.slot. \
	--plugin-opt=-movable-region-stub-section-prefix=.movable.stub. \
	--plugin-opt=-movable-region-prefix=.movable.region. \
	--plugin-opt=-movable-region-stub-prefix=__movable_stub_ \
	--plugin-opt=-movable-region-stub-swi-number=-2 \
	--plugin-opt=-movable-region-map-file-list=./apps/common/movable/funcname.txt \
	--plugin-opt=-movable-region-section-map-file-list=$(BUILD)/section.txt \
	--plugin-opt=-movable-region-exclude-func-file-list=./apps/common/movable/exclude.txt \
	--plugin-opt=-pi32v2-large-program=true \
	--plugin-opt=-pi32v2-csync-before-rti=true \
	--start-group \
	./cpu/wl83/liba/cpu.a \
	./cpu/wl83/liba/event.a \
	./cpu/wl83/liba/system.a \
	./cpu/wl83/liba/cfg_tool.a \
	./cpu/wl83/liba/fs.a \
	./cpu/wl83/liba/common_lib.a \
	./cpu/wl83/liba/update.a \
	./cpu/wl83/liba/video.a \
	--end-group \
	./include_lib/newlib/pi32v2-lib/libm.a \
	./include_lib/newlib/pi32v2-lib/libc.a \
	./include_lib/newlib/pi32v2-lib/libcompiler_rt.a \
	-T$(BUILD)/sdk.ld \
	-M=$(BUILD)/devkit.map \
	--plugin-opt=mcpu=r3 \
	--plugin-opt=-mattr=+fprev1 \



.DEFAULT_GOAL := all
.PHONY: all
all: $(BUILD)/devkit.elf $(BUILD)/isd_config.ini

$(BUILD)/devkit.elf: $(OBJECTS) $(BUILD)/sdk.ld $(BUILD)/sdk_used_list.used $(BUILD)/section.txt $(APP_DIR)/Makefile $(filter %.a,$(LFLAGS))
	$(file >$(BUILD)/devkit-objects.txt,$(OBJECTS))
	"$(LD)" -o $@ @$(BUILD)/devkit-objects.txt $(LFLAGS)

$(BUILD)/obj/devkit/%.c.o: $(APP_DIR)/%.c $(APP_DIR)/Makefile
	@mkdir_win -p $(@D)
	"$(CC)" $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD)/obj/%.c.o: %.c $(APP_DIR)/Makefile
	@mkdir_win -p $(@D)
	"$(CC)" $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD)/obj/%.S.o: %.S $(APP_DIR)/Makefile
	@mkdir_win -p $(@D)
	"$(CC)" $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD)/sdk.ld: cpu/wl83/sdk_ld.c cpu/wl83/sdk_ld_sdram.c cpu/wl83/sdk_used_list.c cpu/wl83/maskrom_stubs.ld
$(BUILD)/sdk_used_list.used: cpu/wl83/sdk_used_list.c
$(BUILD)/section.txt: apps/common/movable/section.c
$(BUILD)/isd_config.ini: cpu/wl83/tools/isd_config_rule.c

$(BUILD)/sdk.ld $(BUILD)/sdk_used_list.used $(BUILD)/section.txt $(BUILD)/isd_config.ini: $(APP_DIR)/app_config.h $(APP_DIR)/Makefile
	"$(CC)" $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P $(firstword $(filter %.c,$^)) -o $@

-include $(addsuffix .d,$(OBJECTS))
