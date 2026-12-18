# Run from this board directory. Root build.py owns SDK validation and packaging.
.DEFAULT_GOAL := all
ROOT := $(abspath ../../../..)
SDK := $(ROOT)/sdk
APP := $(ROOT)/firmware/codex_pet
PORT := $(ROOT)/firmware/port
TARGET := $(if $(filter 1,$(AQUARIUM)),aquarium,codex_pet)
LEAN_UI := $(filter 1,$(AQUARIUM))
OUT_DIR := $(ROOT)/.build/$(TARGET)
TOOL_DIR ?= $(ROOT)/tools/pi32/bin
BUILD_DIR ?= $(OUT_DIR)/obj
PACK_DIR ?= $(OUT_DIR)/pack
OUT_ELF ?= $(OUT_DIR)/$(TARGET).elf
OBJ_FILE := $(BUILD_DIR)/objects.rsp
MAP_FILE := $(OUT_DIR)/$(TARGET).map

ifeq ($(OS),Windows_NT)
CC := "$(TOOL_DIR)/clang.exe"
CXX := $(CC)
LD := "$(TOOL_DIR)/pi32v2-lto-wrapper.exe"
# Python's mkdir accepts drive-qualified paths reliably, unlike the vendor mkdir helper.
MKDIR := python -c "import pathlib,sys; pathlib.Path(sys.argv[1]).mkdir(parents=True, exist_ok=True)"
else
CC := "$(TOOL_DIR)/clang"
CXX := $(CC)
LD := "$(TOOL_DIR)/lto-wrapper"
MKDIR := mkdir -p
endif
ifneq ($(abspath $(BUILD_DIR))|$(abspath $(PACK_DIR))|$(abspath $(OUT_ELF)),$(OUT_DIR)/obj|$(OUT_DIR)/pack|$(OUT_DIR)/$(TARGET).elf)
$(error 构建产物必须位于 $(OUT_DIR) 下)
endif

# 编译参数设置
CFLAGS := \
	-target pi32v2 \
	-integrated-as \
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
	-w \
	-fno-unwind-tables \
	-ffunction-sections \
	-fdata-sections \
	-fmessage-length=0 \


# C++额外的编译参数
CXXFLAGS := \
	-std=gnu++14 \
	-fno-exceptions \
	-fno-rtti \


# 宏定义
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
	-DCOREMARK_COMMIT_HASH=\"d5fad6bd094899101a4e5fd53af7298160ced6ab\" \
	-D_XOPEN_SOURCE=700 \
	-D_GNU_SOURCE \
	-D__ELF__ \
	-DUSE_LVGL_V9_UI_DEMO \
	-DTCFG_WIFI_ENABLE=1 \
	-DCONFIG_NET_ENABLE \
	-DCONFIG_BT_ENABLE

ifeq ($(LEAN_UI),)
DEFINES += \
	-DFT2_BUILD_LIBRARY \
	-DCONFIG_LV_USE_FREETYPE=1 \
	-DCONFIG_LV_FREETYPE_CACHE_FT_GLYPH_CNT=256
endif


ifeq ($(DEVKIT_WORKSPACE),1)
DEFINES += -DCONFIG_DEVKIT_WORKSPACE=1
endif

ifeq ($(AQUARIUM),1)
DEFINES += -DCONFIG_AQUARIUM=1 -DLV_LVGL_H_INCLUDE_SIMPLE
endif

# 头文件搜索路径
INCLUDES := \
	-I$(PORT)/include \
	-I$(SDK)/apps/common/lvgl_v9/src/draw/jl/jlvg \
	-I$(SDK)/include_lib/c++ \
	-I$(SDK)/include_lib/c++/include \
	-I$(SDK)/include_lib/newlib/include \
	-I$(SDK)/include_lib/c++/simple_pthread \
	-I$(SDK)/include_lib \
	-I$(SDK)/include_lib/driver \
	-I$(SDK)/include_lib/driver/device \
	-I$(SDK)/include_lib/driver/device/usb \
	-I$(SDK)/include_lib/driver/device/usb/device \
	-I$(SDK)/include_lib/driver/device/usb/host \
	-I$(SDK)/include_lib/driver/cpu/wl83 \
	-I$(SDK)/include_lib/driver/cpu/wl83/asm \
	-I$(SDK)/include_lib/system \
	-I$(SDK)/include_lib/system/generic \
	-I$(SDK)/include_lib/btctrler \
	-I$(SDK)/include_lib/btctrler/port/wl83 \
	-I$(SDK)/include_lib/btstack \
	-I$(SDK)/apps/common/config/include \
	-I$(SDK)/include_lib/net \
	-I$(SDK)/include_lib/net/mbedtls_3_4_0 \
	-I$(SDK)/include_lib/net/lwip_2_2_0/lwip/src/include \
	-I$(SDK)/include_lib/net/lwip_2_2_0/lwip/src/include/lwip \
	-I$(SDK)/include_lib/net/lwip_2_2_0/lwip/port \
	-I$(SDK)/include_lib/net/lwip_2_2_0/lwip/app \
	-I$(SDK)/include_lib/btctrler/port/wl83 \
	-I$(SDK)/include_lib/update \
	-I$(SDK)/include_lib/btstack/third_party/common \
	-I$(SDK)/include_lib/btstack/third_party/rcsp \
	-I$(SDK)/include_lib/utils \
	-I$(SDK)/include_lib/utils/syscfg \
	-I$(SDK)/include_lib/utils/event \
	-I$(SDK)/apps \
	-I$(SDK)/apps/common/include \
	-I$(SDK)/apps/common \
	-I$(SDK)/apps/common/usb \
	-I$(SDK)/apps/common/usb/include \
	-I$(SDK)/apps/common/usb/include/host \
	-I$(SDK)/apps/common/usb/device \
	-I$(SDK)/apps/common/usb/host \
	-I$(APP)/include \
	-I$(APP)/components/axs15260d \
	-I$(APP)/components/ws2812 \
	-I$(APP)/components/codex_pet \
	-I$(APP)/components/codex_pet/include \
	-I$(APP)/board/wl83 \
	-I$(SDK)/apps/common/lcd/include \
	-I$(SDK)/apps/common/lvgl_v9 \
	-I$(SDK)/apps/common/lvgl_v9/src \
	-I$(SDK)/include_lib/net/cJSON_common \
	-I$(SDK)/apps/common/lvgl_v9/examples/porting \
	-I$(SDK)/apps/common/example/third_party/freetype/include \
	-I$(SDK)/include_lib/system/os \
	-I$(SDK)/apps/common/system \
	-I$(SDK)/apps/common/system/perf_counter \
	-I$(SDK)/apps/common/dev_manager \
	-I$(SDK)/apps/common/file_operate \
	-I$(SDK)/audio \
	-I$(SDK)/audio/interface \
	-I$(SDK)/audio/interface/includes \
	-I$(SDK)/audio/effect \
	-I$(SDK)/audio/effect/spatial_effect \
	-I$(SDK)/audio/framework/include \
	-I$(SDK)/audio/framework/plugs/source \
	-I$(SDK)/audio/common \
	-I$(SDK)/audio/common/config \
	-I$(SDK)/audio/cpu/wl83 \
	-I$(SDK)/audio/cpu/wl83/audio_dai \
	-I$(SDK)/include_lib/server \
	-I$(SDK)/include_lib/server/media \
	-I$(SDK)/include_lib/media \
	-I$(SDK)/include_lib/media/cpu/wl83 \
	-I$(SDK)/include_lib/media/cpu/wl83/asm \
	-I$(SDK)/include_lib/media/framework/include \


# 需要编译的 .c 文件
c_SRC_FILES := \
	$(SDK)/apps/common/c++/cpp_run_init.c \
	$(SDK)/apps/common/config/log_config/lib_driver_config.c \
	$(SDK)/apps/common/config/log_config/lib_power_config.c \
	$(SDK)/apps/common/config/log_config/lib_system_config.c \
	$(SDK)/apps/common/config/log_config/lib_update_config.c \
	$(PORT)/system/user_cfg.c \
	$(SDK)/apps/common/config/bt_profile_config.c \
	$(SDK)/apps/common/config/log_config/lib_btctrler_config.c \
	$(PORT)/system/lib_btstack_config.c \
	$(SDK)/apps/common/debug/debug.c \
	$(SDK)/apps/common/debug/debug_user.c \
	$(SDK)/apps/common/debug/dlog_config.c \
	$(SDK)/apps/common/dma2d_gpu/dma2d_common_api.c \
	$(if $(LEAN_UI),, \
		$(SDK)/apps/common/example/third_party/freetype/src/autofit/autofit.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftbase.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftbitmap.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftdebug.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftglyph.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftinit.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftmm.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftstroke.c \
		$(SDK)/apps/common/example/third_party/freetype/src/base/ftsystem.c \
		$(SDK)/apps/common/example/third_party/freetype/src/bdf/bdf.c \
		$(SDK)/apps/common/example/third_party/freetype/src/bzip2/ftbzip2.c \
		$(SDK)/apps/common/example/third_party/freetype/src/cache/ftcache.c \
		$(SDK)/apps/common/example/third_party/freetype/src/cff/cff.c \
		$(SDK)/apps/common/example/third_party/freetype/src/cid/type1cid.c \
		$(SDK)/apps/common/example/third_party/freetype/src/dlg/dlgwrap.c \
		$(SDK)/apps/common/example/third_party/freetype/src/gxvalid/gxvalid.c \
		$(SDK)/apps/common/example/third_party/freetype/src/gzip/ftgzip.c \
		$(SDK)/apps/common/example/third_party/freetype/src/lzw/ftlzw.c \
		$(SDK)/apps/common/example/third_party/freetype/src/otvalid/otvalid.c \
		$(SDK)/apps/common/example/third_party/freetype/src/pcf/pcf.c \
		$(SDK)/apps/common/example/third_party/freetype/src/pfr/pfr.c \
		$(SDK)/apps/common/example/third_party/freetype/src/psaux/psaux.c \
		$(SDK)/apps/common/example/third_party/freetype/src/pshinter/pshinter.c \
		$(SDK)/apps/common/example/third_party/freetype/src/psnames/psnames.c \
		$(SDK)/apps/common/example/third_party/freetype/src/raster/raster.c \
		$(SDK)/apps/common/example/third_party/freetype/src/sdf/sdf.c \
		$(SDK)/apps/common/example/third_party/freetype/src/sfnt/sfnt.c \
		$(SDK)/apps/common/example/third_party/freetype/src/smooth/smooth.c \
		$(SDK)/apps/common/example/third_party/freetype/src/svg/svg.c \
		$(SDK)/apps/common/example/third_party/freetype/src/truetype/truetype.c \
		$(SDK)/apps/common/example/third_party/freetype/src/type1/type1.c \
		$(SDK)/apps/common/example/third_party/freetype/src/type42/type42.c \
		$(SDK)/apps/common/example/third_party/freetype/src/winfonts/winfnt.c \
	) \
	$(SDK)/apps/common/iic/iic.c \
	$(SDK)/apps/common/iic/iic_api.c \
	$(SDK)/apps/common/iic/software_iic.c \
	$(SDK)/apps/common/key/adkey.c \
	$(SDK)/apps/common/key/adkey_rtcvdd.c \
	$(SDK)/apps/common/key/ctmu_touch_key.c \
	$(SDK)/apps/common/key/iokey.c \
	$(SDK)/apps/common/key/irkey.c \
	$(SDK)/apps/common/key/key_driver.c \
	$(SDK)/apps/common/key/matrix_keyboard.c \
	$(SDK)/apps/common/key/rdec_key.c \
	$(SDK)/apps/common/key/slidekey.c \
	$(SDK)/apps/common/key/tent600_key.c \
	$(SDK)/apps/common/key/touch_key.c \
	$(SDK)/apps/common/key/uart_key.c \
	$(SDK)/apps/common/lcd/lcd_driver/lcd_driver.c \
	$(PORT)/display/fb_combine.c \
	$(PORT)/display/fb_lcd.c \
	$(PORT)/display/fb_out_dev.c \
	$(SDK)/apps/common/lcd/lcd_driver/fb_component/fb_rotate.c \
	$(APP)/components/axs15260d/axs15260d_driver.c \
	$(APP)/components/axs15260d/axs15260d_app.c \
	$(APP)/components/ws2812/ws2812.c \
	$(SDK)/apps/common/system/init.c \
	$(SDK)/apps/common/system/init_expand.c \
	$(PORT)/system/device_mount.c \
	$(SDK)/apps/common/system/mem_mmu.c \
	$(SDK)/apps/common/system/perf_counter/example/main.c \
	$(SDK)/apps/common/system/perf_counter/perf_counter.c \
	$(SDK)/apps/common/system/version.c \
	$(if $(filter 1,$(DEVKIT_WORKSPACE)),$(PORT)/update/fs_update.c) \
	$(PORT)/update/update.c \
	$(PORT)/usb/descriptor.c \
	$(PORT)/usb/printer.c \
	$(SDK)/apps/common/usb/device/msd_upgrade.c \
	$(PORT)/usb/cdc.c \
	$(PORT)/usb/msd.c \
	$(PORT)/usb/hid.c \
	$(SDK)/apps/common/usb/device/uac1.c \
	$(SDK)/apps/common/usb/device/uac_stream.c \
	$(PORT)/usb/task_pc.c \
	$(SDK)/apps/common/usb/device/usb_device.c \
	$(PORT)/usb/user_setup.c \
	$(SDK)/apps/common/usb/usb_config.c \
	$(SDK)/apps/common/usb/usb_epbuf_manager.c \
	$(SDK)/apps/common/config/log_config/lib_ui_config.c \
	$(PORT)/display/tp_driver.c \
	$(PORT)/display/axs15260.c \
	$(PORT)/display/lv_port_disp.c \
	$(PORT)/display/lv_port_indev.c \
	$(SDK)/apps/common/lvgl_v9/examples/porting/lv_port_fs.c \
	$(if $(LEAN_UI),, \
	$(SDK)/apps/common/lvgl_v9/demos/widgets/lv_demo_widgets.c \
	$(SDK)/apps/common/lvgl_v9/demos/widgets/assets/img_clothes.c \
	$(SDK)/apps/common/lvgl_v9/demos/widgets/assets/img_demo_widgets_avatar.c \
	$(SDK)/apps/common/lvgl_v9/demos/widgets/assets/img_demo_widgets_needle.c \
	$(SDK)/apps/common/lvgl_v9/demos/widgets/assets/img_lvgl_logo.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/lv_demo_benchmark.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_avatar.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_lvgl_logo_argb.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_lvgl_logo_rgb.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_12_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_14_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_16_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_18_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_20_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_24_aligned.c \
	$(SDK)/apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_26_aligned.c \
	) \
	$(PORT)/display/lvgl_main.c \
	$(APP)/app_main.c \
	$(APP)/app_lvgl_page.c \
	$(APP)/app_log_shim.c \
	$(if $(LEAN_UI),,$(APP)/components/codex_pet/src/fonts/font_dingtalk_20.c) \
	$(if $(LEAN_UI),,$(APP)/components/codex_pet/src/fonts/font_dingtalk_40.c) \
	$(if $(LEAN_UI),,$(APP)/components/codex_pet/src/fonts/font_superscript_two.c) \
	$(APP)/board/wl83/board.c \
	$(APP)/board/wl83/sgm41542s.c \
	$(APP)/components/codex_pet/src/codex_main.c \
	$(APP)/components/codex_pet/src/codex_theme.c \
	$(APP)/components/codex_pet/src/codex_hw_test.c \
	$(PORT)/net/wifi_conf.c \
	$(APP)/components/codex_pet/src/codex_pet.c \
	$(APP)/components/codex_pet/src/codex_gpt_mjpg.c \
	$(APP)/components/codex_pet/src/codex_bubble.c \
	$(APP)/components/codex_pet/src/codex_feed.c \
	$(if $(filter 1,$(DEVKIT_WORKSPACE)),$(APP)/components/codex_pet/src/chipmoe_web_update.c) \
	$(APP)/components/codex_pet/src/codex_link.c \
	$(APP)/components/codex_pet/src/codex_quota_bar.c \
	$(APP)/components/codex_pet/src/codex_pet_storage.c \
	$(APP)/components/codex_pet/src/codex_sound_jieli.c \
	$(APP)/components/codex_pet/src/codex_clock.c \
	$(APP)/components/codex_pet/src/codex_audio_compat.c \
	$(APP)/components/codex_pet/src/codex_usb_stub.c \
	$(APP)/components/codex_pet/src/codex_usb_mic.c \
	$(APP)/components/codex_pet/src/codex_udisk_jieli.c \
	$(APP)/components/codex_pet/src/generated/codex_app_logo.c \
	$(APP)/components/codex_pet/src/generated/chatgpt_logo.c \
	$(APP)/components/codex_pet/src/generated/codebuddy_art.c \
	$(APP)/components/codex_pet/src/generated/workbuddy_logo.c \
	$(APP)/components/codex_pet/src/generated/provider_logos.c \
	$(APP)/components/codex_pet/src/generated/codex_zap_icon.c \
	$(APP)/components/codex_pet/src/generated/codex_sound_icons.c \
	$(if $(LEAN_UI),,$(APP)/components/codex_pet/src/generated/codex_emoji_font.c) \
	$(SDK)/cpu/wl83/adc_api.c \
	$(PORT)/system/debug.c \
	$(SDK)/cpu/wl83/debug_exception.c \
	$(SDK)/cpu/wl83/setup.c \
	$(SDK)/audio/common/amplitude_statistic.c \
	$(SDK)/audio/common/audio_build_needed.c \
	$(SDK)/audio/common/audio_dvol.c \
	$(SDK)/audio/common/audio_event_handler.c \
	$(SDK)/audio/common/audio_general.c \
	$(SDK)/audio/common/audio_node_config.c \
	$(SDK)/audio/common/audio_noise_gate.c \
	$(SDK)/audio/common/audio_plc.c \
	$(SDK)/audio/common/audio_utils.c \
	$(PORT)/audio/audio_volume_mixer.c \
	$(SDK)/audio/common/bt_audio_energy_detection.c \
	$(SDK)/audio/common/common_func.c \
	$(SDK)/audio/common/frame_length_adaptive.c \
	$(SDK)/audio/common/jlstream_event_handler.c \
	$(SDK)/audio/common/uartPcmSender.c \
	$(SDK)/audio/cpu/wl83/audio_accelerator/hw_fft.c \
	$(SDK)/audio/cpu/wl83/audio_config.c \
	$(SDK)/audio/cpu/wl83/audio_dai/audio_iis.c \
	$(SDK)/audio/cpu/wl83/audio_dai/audio_link.c \
	$(SDK)/audio/cpu/wl83/audio_dai/audio_pdm.c \
	$(SDK)/audio/cpu/wl83/audio_setup.c \
	$(SDK)/audio/cpu/wl83/media_memory_manager.c \
	$(PORT)/audio/volume_node.c \
	$(SDK)/audio/framework/plugs/source/source_dev4_file.c \
	$(SDK)/audio/interface/player/file_player.c \
	$(PORT)/audio/tone_player.c \
	$(SDK)/audio/interface/player/reference_time.c \
	$(SDK)/audio/interface/player/vir_source_player.c \
	$(SDK)/audio/log_config/lib_media_config.c \
	$(SDK)/audio/music/audio_dec_midi_ctrl.c \
	$(SDK)/audio/music/audio_dec_midi_file.c \
	$(SDK)/audio/music/breakpoint.c \
	$(SDK)/audio/music/music_decrypt.c \
	$(SDK)/audio/music/music_id3.c \
	$(SDK)/audio/music/music_player.c \


# 需要编译的 .S 文件
S_SRC_FILES := \
	$(SDK)/include_lib/driver/version.z.S \
	$(SDK)/include_lib/system/version.z.S \
	$(SDK)/include_lib/update/version.z.S \
	$(SDK)/include_lib/utils/version.z.S \
	$(SDK)/lib/utils/version.z.S \


# 需要编译的 .cpp 文件
cpp_SRC_FILES := \
	$(SDK)/apps/common/c++/cxx_runtime.cpp \


# 链接参数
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
	$(SDK)/cpu/wl83/liba/wl_wifi.a \
	$(SDK)/cpu/wl83/liba/hsm.a \
	$(SDK)/cpu/wl83/liba/lwip_2_2_0.a \
	$(SDK)/cpu/wl83/liba/crypto_toolbox_Osize.a \
	$(SDK)/cpu/wl83/liba/lib_ccm_aes.a \
	$(SDK)/cpu/wl83/liba/wl_rf_common.a \
	$(SDK)/cpu/wl83/liba/event.a \
	$(SDK)/cpu/wl83/liba/btstack.a \
	$(SDK)/cpu/wl83/liba/btctrler.a \
	$(SDK)/cpu/wl83/liba/lib_ccm_aes.a \
	$(SDK)/cpu/wl83/liba/system.a \
	$(SDK)/cpu/wl83/liba/cfg_tool.a \
	$(SDK)/cpu/wl83/liba/fs.a \
	$(SDK)/cpu/wl83/liba/video.a \
	$(SDK)/cpu/wl83/liba/lvgl_v9_extend.a \
	$(SDK)/cpu/wl83/liba/common_lib.a \
	$(SDK)/cpu/wl83/liba/update.a \
	$(SDK)/cpu/wl83/liba/json.a \
	$(SDK)/cpu/wl83/liba/cJSON.a \
	$(SDK)/cpu/wl83/liba/media.a \
	$(SDK)/cpu/wl83/liba/media/lib_mp3_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_m4a_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_mty_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_f2a_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_wav_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_wtg_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_wtgv2_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_flac_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_ape_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_amr_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_amr_wb_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_dts_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_wma_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_sbc_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_midi_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_bt_aac_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_ogg_opus_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_ogg_vorbis_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_ldac_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_lhdcv4_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_lhdcv5_dec.a \
	$(SDK)/cpu/wl83/liba/media/lib_jla_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_jla_v2_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_jla_ll_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_jla_lw_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_lc3_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_jl_codec_common.a \
	$(SDK)/cpu/wl83/liba/media/lib_mp3_dec_stream.a \
	$(SDK)/cpu/wl83/liba/media/lib_msbc_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_speex_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_mp2_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_adpcm_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_adpcm_ima_codec.a \
	$(SDK)/cpu/wl83/liba/media/lib_aac_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_amr_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_amr_wb_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_mp3_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_opus_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_sbc_eng.a \
	$(SDK)/cpu/wl83/liba/media/lib_bt_hash_enc.a \
	$(SDK)/cpu/wl83/liba/media/lib_advaudio_plc.a \
	$(SDK)/cpu/wl83/liba/media/libJLsp.a \
	$(SDK)/cpu/wl83/liba/media/libAptFilt.a \
	$(SDK)/cpu/wl83/liba/media/libEchoSuppress.a \
	$(SDK)/cpu/wl83/liba/media/libNoiseSuppress.a \
	$(SDK)/cpu/wl83/liba/media/libAdaptiveEchoSuppress.a \
	$(SDK)/cpu/wl83/liba/media/libSplittingFilter.a \
	$(SDK)/cpu/wl83/liba/media/libDelayEstimate.a \
	$(SDK)/cpu/wl83/liba/media/libDualMicSystem.a \
	$(SDK)/cpu/wl83/liba/media/libSMS_TDE.a \
	$(SDK)/cpu/wl83/liba/media/libSAS.a \
	$(SDK)/cpu/wl83/liba/media/libAec.a \
	$(SDK)/cpu/wl83/liba/media/libFFT.a \
	$(SDK)/cpu/wl83/liba/media/libDynamicEQ.a \
	$(SDK)/cpu/wl83/liba/media/libDynamicEQPro.a \
	$(SDK)/cpu/wl83/liba/media/libLoudness.a \
	$(SDK)/cpu/wl83/liba/media/libLlns.a \
	$(SDK)/cpu/wl83/liba/media/libHowling.a \
	$(SDK)/cpu/wl83/liba/media/libCrossoverCoff.a \
	$(SDK)/cpu/wl83/liba/media/libDrc.a \
	$(SDK)/cpu/wl83/liba/media/libDrcDetect.a \
	$(SDK)/cpu/wl83/liba/media/libDrcAdvance.a \
	$(SDK)/cpu/wl83/liba/media/libVoiceChanger.a \
	$(SDK)/cpu/wl83/liba/media/libFrequencyShift.a \
	$(SDK)/cpu/wl83/liba/media/libFrequencyCompressor.a \
	$(SDK)/cpu/wl83/liba/media/libReverb.a \
	$(SDK)/cpu/wl83/liba/media/libReverbCal.a \
	$(SDK)/cpu/wl83/liba/media/libPitchSpeed.a \
	$(SDK)/cpu/wl83/liba/media/libHarmonicExciter.a \
	$(SDK)/cpu/wl83/liba/media/libResampleFastCal.a \
	$(SDK)/cpu/wl83/liba/media/libChorus.a \
	$(SDK)/cpu/wl83/liba/media/libPlateReverbAdv.a \
	$(SDK)/cpu/wl83/liba/media/libPcmDelay.a \
	$(SDK)/cpu/wl83/liba/media/libPingPongDelay.a \
	$(SDK)/cpu/wl83/liba/media/libThreeDEffect.a \
	$(SDK)/cpu/wl83/liba/media/libAutoWah.a \
	$(SDK)/cpu/wl83/liba/media/libSpectrum.a \
	$(SDK)/cpu/wl83/liba/media/libSpectrumShow.a \
	$(SDK)/cpu/wl83/liba/media/libStereoWidener.a \
	$(SDK)/cpu/wl83/liba/media/libStereoSpatialWider.a \
	$(SDK)/cpu/wl83/liba/media/libStereoMtapsEcho.a \
	$(SDK)/cpu/wl83/liba/media/libSurroundEffect.a \
	$(SDK)/cpu/wl83/liba/media/libVirtualBass.a \
	$(SDK)/cpu/wl83/liba/media/libVirtualBassClassic.a \
	$(SDK)/cpu/wl83/liba/media/libHowlingGate.a \
	$(SDK)/cpu/wl83/liba/media/libDistortion.a \
	$(SDK)/cpu/wl83/liba/media/libDistortionEXP.a \
	$(SDK)/cpu/wl83/liba/media/libNoisegate.a \
	$(SDK)/cpu/wl83/liba/media/libNoisegatePro.a \
	$(SDK)/cpu/wl83/liba/media/libIIRFilter.a \
	$(SDK)/cpu/wl83/liba/media/libLimiter.a \
	$(SDK)/cpu/wl83/liba/media/libBfilterFun.a \
	$(SDK)/cpu/wl83/liba/media/lib_phaser.a \
	$(SDK)/cpu/wl83/liba/media/lib_flanger.a \
	$(SDK)/cpu/wl83/liba/media/lib_chorus_adv.a \
	$(SDK)/cpu/wl83/liba/media/lib_pingpong_echo.a \
	$(SDK)/cpu/wl83/liba/media/lib_wanson_asr.a \
	$(SDK)/cpu/wl83/liba/libvad.a \
	$(SDK)/cpu/wl83/liba/lib_sound_wave.a \
	$(SDK)/cpu/wl83/liba/wpasupplicant.a \
	$(SDK)/cpu/wl83/liba/libcrypto_mbedtls.a \
	$(SDK)/cpu/wl83/liba/libmbedtls_3_4_0.a \
	--end-group \
	$(SDK)/include_lib/c++/libstdc++/ucos/libemutls.a \
	$(SDK)/include_lib/c++/libstdc++/ucos/libc++.a \
	$(SDK)/include_lib/c++/libstdc++/ucos/libc++abi.a \
	$(SDK)/include_lib/newlib/pi32v2-lib/libm.a \
	$(SDK)/include_lib/newlib/pi32v2-lib/libc.a \
	$(SDK)/include_lib/newlib/pi32v2-lib/libcompiler_rt.a \
	-T$(BUILD_DIR)/sdk.ld \
	-M=$(MAP_FILE) \
	--plugin-opt=mcpu=r3 \
	--plugin-opt=-mattr=+fprev1 \



rwildcard = $(foreach d,$(wildcard $1*),$(call rwildcard,$d/,$2) $(filter $(subst *,%,$2),$d))

LVGL_V9_SRC_DIR := $(SDK)/apps/common/lvgl_v9/src
LVGL_V9_SRC_FILES := \
	$(wildcard $(LVGL_V9_SRC_DIR)/*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/core/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/display/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/draw/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/font/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/indev/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/layouts/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/libs/bin_decoder/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/libs/bmp/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/libs/freetype/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/misc/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/others/sysmon/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/osal/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/stdlib/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/themes/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/tick/,*.c) \
	$(call rwildcard,$(LVGL_V9_SRC_DIR)/widgets/,*.c)

ifeq ($(AQUARIUM),1)
c_SRC_FILES += $(APP)/aquarium/aquarium_ui.c $(APP)/aquarium/aquarium_3d.c $(APP)/aquarium/aquarium_sound.c $(APP)/aquarium/aquarium_link.c $(APP)/aquarium/aquarium_usb.c $(APP)/aquarium/aquarium_dave.c $(LVGL_V9_SRC_DIR)/libs/tiny_ttf/lv_tiny_ttf.c
endif
# These platform-specific LVGL units are replaced by our out-of-tree port.
PORT_JLVG := lv_draw_jlvg.c lv_draw_jlvg_common.c lv_draw_jlvg_fill.c lv_draw_jlvg_img.c
c_SRC_FILES += $(filter-out $(addprefix $(LVGL_V9_SRC_DIR)/draw/jl/jlvg/,$(PORT_JLVG)),$(LVGL_V9_SRC_FILES))
c_SRC_FILES += $(addprefix $(PORT)/display/,$(PORT_JLVG))


# Keep SDK, application, and port object paths in separate subtrees.
SOURCES := $(c_SRC_FILES) $(S_SRC_FILES) $(cpp_SRC_FILES)
OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(patsubst $(ROOT)/%,%,$(SOURCES))))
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
	$(QUIET) python "$(ROOT)/build.py" --target $(TARGET) --tool-dir "$(TOOL_DIR)"

build: $(OUT_ELF) $(PACK_INPUTS)

$(OUT_ELF): $(OBJECTS) $(LINK_INPUTS) $(filter %.a,$(LFLAGS)) $(SDK)/apps/common/movable/funcname.txt $(SDK)/apps/common/movable/exclude.txt Makefile
	$(info +LINK $@)
	$(file >$(OBJ_FILE),$(OBJECTS))
	$(QUIET) $(LD) -o $@ @$(OBJ_FILE) $(LFLAGS)

$(BUILD_DIR)/sdk.ld: $(SDK)/cpu/wl83/sdk_ld.c
$(BUILD_DIR)/sdk_used_list.used: $(SDK)/cpu/wl83/sdk_used_list.c
$(BUILD_DIR)/section.txt: $(SDK)/apps/common/movable/section.c
$(PACK_DIR)/isd_config.ini: $(PORT)/system/isd_config_rule.c
$(PACK_DIR)/isd_config_loader.ini: $(SDK)/cpu/wl83/tools/isd_config_rule_loader.c
$(LINK_INPUTS) $(PACK_INPUTS): Makefile
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P -MMD -MP -MF $@.d -MT $@ $(firstword $(filter %.c,$^)) -o $@

ifeq ($(AQUARIUM),1)
$(BUILD_DIR)/firmware/codex_pet/aquarium/%.c.o: CFLAGS := $(filter-out -w,$(CFLAGS)) $(COVER_WARN_FLAGS)
endif

$(BUILD_DIR)/%.c.o: $(ROOT)/%.c Makefile
	$(info +CC $<)
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD_DIR)/%.S.o: $(ROOT)/%.S Makefile
	$(info +AS $<)
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

$(BUILD_DIR)/%.cpp.o: $(ROOT)/%.cpp Makefile
	$(info +CXX $<)
	$(QUIET) $(MKDIR) "$(@D)"
	$(QUIET) $(CXX) $(CXXFLAGS) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MP -MF $@.d -c $< -o $@

-include $(addsuffix .d,$(OBJECTS) $(LINK_INPUTS) $(PACK_INPUTS))
