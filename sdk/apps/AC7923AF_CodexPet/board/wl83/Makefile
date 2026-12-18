
# make 编译并下载
# make VERBOSE=1 显示编译详细过程
# make clean 清除编译临时文件
#
# 本独立包提供 Windows 工具链，根目录 build.cmd 为推荐入口。
#

# 工具路径设置
ifeq ($(OS), Windows_NT)
# Windows 下工具链位置
TOOL_DIR := ../../../../tools/pi32/bin
CC    := clang.exe
CXX   := clang.exe
LD    := pi32v2-lto-wrapper.exe
AR    := llvm-ar.exe
MKDIR := mkdir_win -p
RM    := rm -rf

SYS_LIB_DIR :=
SYS_INC_DIR :=
EXT_CFLAGS  := # Windows 下不需要 -D__SHELL__
export PATH:=$(TOOL_DIR);$(PATH)

## 后处理脚本
FIXBAT          := ../../../../tools/utils/fixbat.exe # 用于处理 utf8->gbk 编码问题
POST_SCRIPT     := ../../../../cpu/wl83/tools/download.bat
RUN_POST_SCRIPT := ..\..\..\..\cpu\wl83\tools\download.bat
else
$(error 本独立工程仅支持随包提供的 Windows 工具链)
endif

CC  := $(TOOL_DIR)/$(CC)
CXX := $(TOOL_DIR)/$(CXX)
LD  := $(TOOL_DIR)/$(LD)
AR  := $(TOOL_DIR)/$(AR)
# 输出文件设置
OUT_ELF   := ../../../../cpu/wl83/tools/sdk.elf
OBJ_FILE  := $(OUT_ELF).objs.txt
# 编译路径设置
BUILD_DIR := objs
# 工程路径前缀
ROOT_PREFIX := ../../../..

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
	-DFT2_BUILD_LIBRARY \
	-DCONFIG_LV_USE_FREETYPE=1 \
	-DCONFIG_LV_FREETYPE_CACHE_FT_GLYPH_CNT=256 \


DEFINES += $(EXT_CFLAGS) # 额外的一些定义

# 头文件搜索路径
INCLUDES := \
	-I../../../../include_lib/c++ \
	-I../../../../include_lib/c++/include \
	-I../../../../include_lib/newlib/include \
	-I../../../../include_lib/c++/simple_pthread \
	-I../../../../include_lib \
	-I../../../../include_lib/driver \
	-I../../../../include_lib/driver/device \
	-I../../../../include_lib/driver/device/usb \
	-I../../../../include_lib/driver/device/usb/device \
	-I../../../../include_lib/driver/device/usb/host \
	-I../../../../include_lib/driver/cpu/wl83 \
	-I../../../../include_lib/driver/cpu/wl83/asm \
	-I../../../../include_lib/system \
	-I../../../../include_lib/system/generic \
	-I../../../../include_lib/btctrler \
	-I../../../../include_lib/btctrler/port/wl83 \
	-I../../../../include_lib/update \
	-I../../../../include_lib/btstack/third_party/common \
	-I../../../../include_lib/btstack/third_party/rcsp \
	-I../../../../include_lib/utils \
	-I../../../../include_lib/utils/syscfg \
	-I../../../../include_lib/utils/event \
	-I../../../../apps \
	-I../../../../apps/common/include \
	-I../../../../apps/common \
	-I../../../../apps/common/usb \
	-I../../../../apps/common/usb/include \
	-I../../../../apps/common/usb/include/host \
	-I../../../../apps/common/usb/device \
	-I../../../../apps/common/usb/host \
	-I../../../../apps/AC7923AF_CodexPet/include \
	-I../../../../apps/AC7923AF_CodexPet/components/axs15260d \
	-I../../../../apps/AC7923AF_CodexPet/components/ws2812 \
	-I../../../../apps/AC7923AF_CodexPet/components/codex_pet \
	-I../../../../apps/AC7923AF_CodexPet/components/codex_pet/include \
	-I../../../../apps/AC7923AF_CodexPet/board/wl83 \
	-I../../../../apps/common/lcd/include \
	-I../../../../apps/common/lvgl_v9 \
	-I../../../../apps/common/lvgl_v9/src \
	-I../../../../include_lib/net/cJSON_common \
	-I../../../../apps/common/lvgl_v9/examples/porting \
	-I../../../../apps/common/example/third_party/freetype/include \
	-I../../../../include_lib/system/os \
	-I../../../../apps/common/system \
	-I../../../../apps/common/system/perf_counter \
	-I../../../../apps/common/dev_manager \
	-I../../../../apps/common/file_operate \
	-I../../../../audio \
	-I../../../../audio/interface \
	-I../../../../audio/interface/includes \
	-I../../../../audio/effect \
	-I../../../../audio/effect/spatial_effect \
	-I../../../../audio/framework/include \
	-I../../../../audio/framework/plugs/source \
	-I../../../../audio/common \
	-I../../../../audio/common/config \
	-I../../../../audio/cpu/wl83 \
	-I../../../../audio/cpu/wl83/audio_dai \
	-I../../../../include_lib/server \
	-I../../../../include_lib/server/media \
	-I../../../../include_lib/media \
	-I../../../../include_lib/media/cpu/wl83 \
	-I../../../../include_lib/media/cpu/wl83/asm \
	-I../../../../include_lib/media/framework/include \


# 需要编译的 .c 文件
c_SRC_FILES := \
	../../../../apps/common/c++/cpp_run_init.c \
	../../../../apps/common/config/log_config/lib_driver_config.c \
	../../../../apps/common/config/log_config/lib_power_config.c \
	../../../../apps/common/config/log_config/lib_system_config.c \
	../../../../apps/common/config/log_config/lib_update_config.c \
	../../../../apps/common/config/user_cfg.c \
	../../../../apps/common/debug/debug.c \
	../../../../apps/common/debug/debug_user.c \
	../../../../apps/common/debug/dlog_config.c \
	../../../../apps/common/dma2d_gpu/dma2d_common_api.c \
	../../../../apps/common/example/third_party/freetype/src/autofit/autofit.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftbase.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftbitmap.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftdebug.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftglyph.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftinit.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftmm.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftstroke.c \
	../../../../apps/common/example/third_party/freetype/src/base/ftsystem.c \
	../../../../apps/common/example/third_party/freetype/src/bdf/bdf.c \
	../../../../apps/common/example/third_party/freetype/src/bzip2/ftbzip2.c \
	../../../../apps/common/example/third_party/freetype/src/cache/ftcache.c \
	../../../../apps/common/example/third_party/freetype/src/cff/cff.c \
	../../../../apps/common/example/third_party/freetype/src/cid/type1cid.c \
	../../../../apps/common/example/third_party/freetype/src/dlg/dlgwrap.c \
	../../../../apps/common/example/third_party/freetype/src/gxvalid/gxvalid.c \
	../../../../apps/common/example/third_party/freetype/src/gzip/ftgzip.c \
	../../../../apps/common/example/third_party/freetype/src/lzw/ftlzw.c \
	../../../../apps/common/example/third_party/freetype/src/otvalid/otvalid.c \
	../../../../apps/common/example/third_party/freetype/src/pcf/pcf.c \
	../../../../apps/common/example/third_party/freetype/src/pfr/pfr.c \
	../../../../apps/common/example/third_party/freetype/src/psaux/psaux.c \
	../../../../apps/common/example/third_party/freetype/src/pshinter/pshinter.c \
	../../../../apps/common/example/third_party/freetype/src/psnames/psnames.c \
	../../../../apps/common/example/third_party/freetype/src/raster/raster.c \
	../../../../apps/common/example/third_party/freetype/src/sdf/sdf.c \
	../../../../apps/common/example/third_party/freetype/src/sfnt/sfnt.c \
	../../../../apps/common/example/third_party/freetype/src/smooth/smooth.c \
	../../../../apps/common/example/third_party/freetype/src/svg/svg.c \
	../../../../apps/common/example/third_party/freetype/src/truetype/truetype.c \
	../../../../apps/common/example/third_party/freetype/src/type1/type1.c \
	../../../../apps/common/example/third_party/freetype/src/type42/type42.c \
	../../../../apps/common/example/third_party/freetype/src/winfonts/winfnt.c \
	../../../../apps/common/iic/iic.c \
	../../../../apps/common/iic/iic_api.c \
	../../../../apps/common/iic/software_iic.c \
	../../../../apps/common/key/adkey.c \
	../../../../apps/common/key/adkey_rtcvdd.c \
	../../../../apps/common/key/ctmu_touch_key.c \
	../../../../apps/common/key/iokey.c \
	../../../../apps/common/key/irkey.c \
	../../../../apps/common/key/key_driver.c \
	../../../../apps/common/key/matrix_keyboard.c \
	../../../../apps/common/key/rdec_key.c \
	../../../../apps/common/key/slidekey.c \
	../../../../apps/common/key/tent600_key.c \
	../../../../apps/common/key/touch_key.c \
	../../../../apps/common/key/uart_key.c \
	../../../../apps/common/lcd/lcd_driver/lcd_driver.c \
	../../../../apps/common/lcd/lcd_driver/fb_component/fb_combine.c \
	../../../../apps/common/lcd/lcd_driver/fb_component/fb_lcd.c \
	../../../../apps/common/lcd/lcd_driver/fb_component/fb_out_dev.c \
	../../../../apps/common/lcd/lcd_driver/fb_component/fb_rotate.c \
	../../../../apps/AC7923AF_CodexPet/components/axs15260d/axs15260d_driver.c \
	../../../../apps/AC7923AF_CodexPet/components/axs15260d/axs15260d_app.c \
	../../../../apps/AC7923AF_CodexPet/components/ws2812/ws2812.c \
	../../../../apps/common/system/init.c \
	../../../../apps/common/system/init_expand.c \
	../../../../apps/common/system/device_mount.c \
	../../../../apps/common/system/mem_mmu.c \
	../../../../apps/common/system/perf_counter/example/main.c \
	../../../../apps/common/system/perf_counter/perf_counter.c \
	../../../../apps/common/system/version.c \
	../../../../apps/common/update/update.c \
	../../../../apps/common/usb/device/descriptor.c \
	../../../../apps/common/usb/device/msd_upgrade.c \
	../../../../apps/common/usb/device/cdc.c \
	../../../../apps/common/usb/device/msd.c \
	../../../../apps/common/usb/device/hid.c \
	../../../../apps/common/usb/device/uac1.c \
	../../../../apps/common/usb/device/uac_stream.c \
	../../../../apps/common/usb/device/task_pc.c \
	../../../../apps/common/usb/device/usb_device.c \
	../../../../apps/common/usb/device/user_setup.c \
	../../../../apps/common/usb/usb_config.c \
	../../../../apps/common/usb/usb_epbuf_manager.c \
	../../../../apps/common/config/log_config/lib_ui_config.c \
	../../../../apps/common/lcd/touch_driver/tp_driver.c \
	../../../../apps/common/lcd/touch_driver/axs15260.c \
	../../../../apps/common/lvgl_v9/examples/porting/lv_port_disp.c \
	../../../../apps/common/lvgl_v9/examples/porting/lv_port_indev.c \
	../../../../apps/common/lvgl_v9/examples/porting/lv_port_fs.c \
	../../../../apps/common/lvgl_v9/demos/widgets/lv_demo_widgets.c \
	../../../../apps/common/lvgl_v9/demos/widgets/assets/img_clothes.c \
	../../../../apps/common/lvgl_v9/demos/widgets/assets/img_demo_widgets_avatar.c \
	../../../../apps/common/lvgl_v9/demos/widgets/assets/img_demo_widgets_needle.c \
	../../../../apps/common/lvgl_v9/demos/widgets/assets/img_lvgl_logo.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/lv_demo_benchmark.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_avatar.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_lvgl_logo_argb.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/img_benchmark_lvgl_logo_rgb.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_12_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_14_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_16_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_18_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_20_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_24_aligned.c \
	../../../../apps/common/lvgl_v9/demos/benchmark/assets/lv_font_benchmark_montserrat_26_aligned.c \
	../../../../apps/common/lvgl_v9/lvgl_main.c \
	../../../../apps/AC7923AF_CodexPet/app_main.c \
	../../../../apps/AC7923AF_CodexPet/app_lvgl_page.c \
	../../../../apps/AC7923AF_CodexPet/app_log_shim.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/fonts/font_dingtalk_20.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/fonts/font_dingtalk_40.c \
	../../../../apps/AC7923AF_CodexPet/board/wl83/board.c \
	../../../../apps/AC7923AF_CodexPet/board/wl83/sgm41542s.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_main.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_pet.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_gpt_mjpg.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_bubble.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_feed.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_link.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_quota_bar.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_pet_storage.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_sound_jieli.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_clock.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_audio_compat.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_usb_stub.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_usb_mic.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/codex_udisk_jieli.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/generated/codex_app_logo.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/generated/chatgpt_logo.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/generated/provider_logos.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/generated/codex_zap_icon.c \
	../../../../apps/AC7923AF_CodexPet/components/codex_pet/src/generated/codex_sound_icons.c \
	../../../../cpu/wl83/adc_api.c \
	../../../../cpu/wl83/debug.c \
	../../../../cpu/wl83/debug_exception.c \
	../../../../cpu/wl83/setup.c \
	../../../../audio/common/amplitude_statistic.c \
	../../../../audio/common/audio_build_needed.c \
	../../../../audio/common/audio_dvol.c \
	../../../../audio/common/audio_event_handler.c \
	../../../../audio/common/audio_general.c \
	../../../../audio/common/audio_node_config.c \
	../../../../audio/common/audio_noise_gate.c \
	../../../../audio/common/audio_plc.c \
	../../../../audio/common/audio_utils.c \
	../../../../audio/common/audio_volume_mixer.c \
	../../../../audio/common/bt_audio_energy_detection.c \
	../../../../audio/common/common_func.c \
	../../../../audio/common/frame_length_adaptive.c \
	../../../../audio/common/jlstream_event_handler.c \
	../../../../audio/common/uartPcmSender.c \
	../../../../audio/cpu/wl83/audio_accelerator/hw_fft.c \
	../../../../audio/cpu/wl83/audio_config.c \
	../../../../audio/cpu/wl83/audio_dai/audio_iis.c \
	../../../../audio/cpu/wl83/audio_dai/audio_link.c \
	../../../../audio/cpu/wl83/audio_dai/audio_pdm.c \
	../../../../audio/cpu/wl83/audio_setup.c \
	../../../../audio/cpu/wl83/media_memory_manager.c \
	../../../../audio/framework/nodes/volume_node.c \
	../../../../audio/framework/plugs/source/source_dev4_file.c \
	../../../../audio/interface/player/file_player.c \
	../../../../audio/interface/player/tone_player.c \
	../../../../audio/interface/player/reference_time.c \
	../../../../audio/interface/player/vir_source_player.c \
	../../../../audio/log_config/lib_media_config.c \
	../../../../audio/music/audio_dec_midi_ctrl.c \
	../../../../audio/music/audio_dec_midi_file.c \
	../../../../audio/music/breakpoint.c \
	../../../../audio/music/music_decrypt.c \
	../../../../audio/music/music_id3.c \
	../../../../audio/music/music_player.c \


# 需要编译的 .S 文件
S_SRC_FILES := \
	../../../../include_lib/driver/version.z.S \
	../../../../include_lib/system/version.z.S \
	../../../../include_lib/update/version.z.S \
	../../../../include_lib/utils/version.z.S \
	../../../../lib/utils/version.z.S \


# 需要编译的 .s 文件
s_SRC_FILES :=


# 需要编译的 .cpp 文件
cpp_SRC_FILES := \
	../../../../apps/common/c++/cxx_runtime.cpp \


# 需要编译的 .cc 文件
cc_SRC_FILES :=


# 需要编译的 .cxx 文件
cxx_SRC_FILES :=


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
	--plugin-opt=save-temps \
	--plugin-opt=-pi32v2-enable-rep-memop \
	--plugin-opt=-emulated-tls \
	--sort-common \
	--plugin-opt=-used-symbol-file=../../../../cpu/wl83/sdk_used_list.used \
	--plugin-opt=-enable-movable-region=true \
	--plugin-opt=-movable-region-section-prefix=.movable.slot. \
	--plugin-opt=-movable-region-stub-section-prefix=.movable.stub. \
	--plugin-opt=-movable-region-prefix=.movable.region. \
	--plugin-opt=-movable-region-stub-prefix=__movable_stub_ \
	--plugin-opt=-movable-region-stub-swi-number=-2 \
	--plugin-opt=-movable-region-map-file-list=../../../../apps/common/movable/funcname.txt \
	--plugin-opt=-movable-region-section-map-file-list=../../../../apps/common/movable/section.txt \
	--plugin-opt=-movable-region-exclude-func-file-list=../../../../apps/common/movable/exclude.txt \
	--plugin-opt=-pi32v2-large-program=true \
	--plugin-opt=-pi32v2-csync-before-rti=true \
	--start-group \
	../../../../cpu/wl83/liba/cpu.a \
	../../../../cpu/wl83/liba/event.a \
	../../../../cpu/wl83/liba/system.a \
	../../../../cpu/wl83/liba/cfg_tool.a \
	../../../../cpu/wl83/liba/fs.a \
	../../../../cpu/wl83/liba/video.a \
	../../../../cpu/wl83/liba/lvgl_v9_extend.a \
	../../../../cpu/wl83/liba/common_lib.a \
	../../../../cpu/wl83/liba/update.a \
	../../../../cpu/wl83/liba/json.a \
	../../../../cpu/wl83/liba/cJSON.a \
	../../../../cpu/wl83/liba/media.a \
	../../../../cpu/wl83/liba/media/lib_mp3_dec.a \
	../../../../cpu/wl83/liba/media/lib_m4a_dec.a \
	../../../../cpu/wl83/liba/media/lib_mty_dec.a \
	../../../../cpu/wl83/liba/media/lib_f2a_dec.a \
	../../../../cpu/wl83/liba/media/lib_wav_dec.a \
	../../../../cpu/wl83/liba/media/lib_wtg_dec.a \
	../../../../cpu/wl83/liba/media/lib_wtgv2_dec.a \
	../../../../cpu/wl83/liba/media/lib_flac_dec.a \
	../../../../cpu/wl83/liba/media/lib_ape_dec.a \
	../../../../cpu/wl83/liba/media/lib_amr_dec.a \
	../../../../cpu/wl83/liba/media/lib_amr_wb_dec.a \
	../../../../cpu/wl83/liba/media/lib_dts_dec.a \
	../../../../cpu/wl83/liba/media/lib_wma_dec.a \
	../../../../cpu/wl83/liba/media/lib_sbc_dec.a \
	../../../../cpu/wl83/liba/media/lib_midi_dec.a \
	../../../../cpu/wl83/liba/media/lib_bt_aac_dec.a \
	../../../../cpu/wl83/liba/media/lib_ogg_opus_dec.a \
	../../../../cpu/wl83/liba/media/lib_ogg_vorbis_dec.a \
	../../../../cpu/wl83/liba/media/lib_ldac_dec.a \
	../../../../cpu/wl83/liba/media/lib_lhdcv4_dec.a \
	../../../../cpu/wl83/liba/media/lib_lhdcv5_dec.a \
	../../../../cpu/wl83/liba/media/lib_jla_codec.a \
	../../../../cpu/wl83/liba/media/lib_jla_v2_codec.a \
	../../../../cpu/wl83/liba/media/lib_jla_ll_codec.a \
	../../../../cpu/wl83/liba/media/lib_jla_lw_codec.a \
	../../../../cpu/wl83/liba/media/lib_lc3_codec.a \
	../../../../cpu/wl83/liba/media/lib_jl_codec_common.a \
	../../../../cpu/wl83/liba/media/lib_mp3_dec_stream.a \
	../../../../cpu/wl83/liba/media/lib_msbc_codec.a \
	../../../../cpu/wl83/liba/media/lib_speex_codec.a \
	../../../../cpu/wl83/liba/media/lib_mp2_codec.a \
	../../../../cpu/wl83/liba/media/lib_adpcm_codec.a \
	../../../../cpu/wl83/liba/media/lib_adpcm_ima_codec.a \
	../../../../cpu/wl83/liba/media/lib_aac_enc.a \
	../../../../cpu/wl83/liba/media/lib_amr_enc.a \
	../../../../cpu/wl83/liba/media/lib_amr_wb_enc.a \
	../../../../cpu/wl83/liba/media/lib_mp3_enc.a \
	../../../../cpu/wl83/liba/media/lib_opus_enc.a \
	../../../../cpu/wl83/liba/media/lib_sbc_eng.a \
	../../../../cpu/wl83/liba/media/lib_bt_hash_enc.a \
	../../../../cpu/wl83/liba/media/lib_advaudio_plc.a \
	../../../../cpu/wl83/liba/media/libJLsp.a \
	../../../../cpu/wl83/liba/media/libAptFilt.a \
	../../../../cpu/wl83/liba/media/libEchoSuppress.a \
	../../../../cpu/wl83/liba/media/libNoiseSuppress.a \
	../../../../cpu/wl83/liba/media/libAdaptiveEchoSuppress.a \
	../../../../cpu/wl83/liba/media/libSplittingFilter.a \
	../../../../cpu/wl83/liba/media/libDelayEstimate.a \
	../../../../cpu/wl83/liba/media/libDualMicSystem.a \
	../../../../cpu/wl83/liba/media/libSMS_TDE.a \
	../../../../cpu/wl83/liba/media/libSAS.a \
	../../../../cpu/wl83/liba/media/libAec.a \
	../../../../cpu/wl83/liba/media/libFFT.a \
	../../../../cpu/wl83/liba/media/libDynamicEQ.a \
	../../../../cpu/wl83/liba/media/libDynamicEQPro.a \
	../../../../cpu/wl83/liba/media/libLoudness.a \
	../../../../cpu/wl83/liba/media/libLlns.a \
	../../../../cpu/wl83/liba/media/libHowling.a \
	../../../../cpu/wl83/liba/media/libCrossoverCoff.a \
	../../../../cpu/wl83/liba/media/libDrc.a \
	../../../../cpu/wl83/liba/media/libDrcDetect.a \
	../../../../cpu/wl83/liba/media/libDrcAdvance.a \
	../../../../cpu/wl83/liba/media/libVoiceChanger.a \
	../../../../cpu/wl83/liba/media/libFrequencyShift.a \
	../../../../cpu/wl83/liba/media/libFrequencyCompressor.a \
	../../../../cpu/wl83/liba/media/libReverb.a \
	../../../../cpu/wl83/liba/media/libReverbCal.a \
	../../../../cpu/wl83/liba/media/libPitchSpeed.a \
	../../../../cpu/wl83/liba/media/libHarmonicExciter.a \
	../../../../cpu/wl83/liba/media/libResampleFastCal.a \
	../../../../cpu/wl83/liba/media/libChorus.a \
	../../../../cpu/wl83/liba/media/libPlateReverbAdv.a \
	../../../../cpu/wl83/liba/media/libPcmDelay.a \
	../../../../cpu/wl83/liba/media/libPingPongDelay.a \
	../../../../cpu/wl83/liba/media/libThreeDEffect.a \
	../../../../cpu/wl83/liba/media/libAutoWah.a \
	../../../../cpu/wl83/liba/media/libSpectrum.a \
	../../../../cpu/wl83/liba/media/libSpectrumShow.a \
	../../../../cpu/wl83/liba/media/libStereoWidener.a \
	../../../../cpu/wl83/liba/media/libStereoSpatialWider.a \
	../../../../cpu/wl83/liba/media/libStereoMtapsEcho.a \
	../../../../cpu/wl83/liba/media/libSurroundEffect.a \
	../../../../cpu/wl83/liba/media/libVirtualBass.a \
	../../../../cpu/wl83/liba/media/libVirtualBassClassic.a \
	../../../../cpu/wl83/liba/media/libHowlingGate.a \
	../../../../cpu/wl83/liba/media/libDistortion.a \
	../../../../cpu/wl83/liba/media/libDistortionEXP.a \
	../../../../cpu/wl83/liba/media/libNoisegate.a \
	../../../../cpu/wl83/liba/media/libNoisegatePro.a \
	../../../../cpu/wl83/liba/media/libIIRFilter.a \
	../../../../cpu/wl83/liba/media/libLimiter.a \
	../../../../cpu/wl83/liba/media/libBfilterFun.a \
	../../../../cpu/wl83/liba/media/lib_phaser.a \
	../../../../cpu/wl83/liba/media/lib_flanger.a \
	../../../../cpu/wl83/liba/media/lib_chorus_adv.a \
	../../../../cpu/wl83/liba/media/lib_pingpong_echo.a \
	../../../../cpu/wl83/liba/media/lib_wanson_asr.a \
	../../../../cpu/wl83/liba/libvad.a \
	../../../../cpu/wl83/liba/lib_sound_wave.a \
	--end-group \
	../../../../include_lib/c++/libstdc++/ucos/libemutls.a \
	../../../../include_lib/c++/libstdc++/ucos/libc++.a \
	../../../../include_lib/c++/libstdc++/ucos/libc++abi.a \
	../../../../include_lib/newlib/pi32v2-lib/libm.a \
	../../../../include_lib/newlib/pi32v2-lib/libc.a \
	../../../../include_lib/newlib/pi32v2-lib/libcompiler_rt.a \
	-T../../../../cpu/wl83/sdk.ld \
	-M=../../../../cpu/wl83/tools/sdk.map \
	--plugin-opt=mcpu=r3 \
	--plugin-opt=-mattr=+fprev1 \



rwildcard = $(foreach d,$(wildcard $1*),$(call rwildcard,$d/,$2) $(filter $(subst *,%,$2),$d))

LVGL_V9_SRC_DIR := ../../../../apps/common/lvgl_v9/src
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

c_SRC_FILES += $(LVGL_V9_SRC_FILES)

c_OBJS    := $(c_SRC_FILES:%.c=%.c.o)
S_OBJS    := $(S_SRC_FILES:%.S=%.S.o)
s_OBJS    := $(s_SRC_FILES:%.s=%.s.o)
cpp_OBJS  := $(cpp_SRC_FILES:%.cpp=%.cpp.o)
cxx_OBJS  := $(cxx_SRC_FILES:%.cxx=%.cxx.o)
cc_OBJS   := $(cc_SRC_FILES:%.cc=%.cc.o)

OBJS      := $(c_OBJS) $(S_OBJS) $(s_OBJS) $(cpp_OBJS) $(cxx_OBJS) $(cc_OBJS)
DEP_FILES := $(OBJS:%.o=%.d)


OBJS      := $(addprefix $(BUILD_DIR)/, $(OBJS:$(ROOT_PREFIX)/%=%))
DEP_FILES := $(addprefix $(BUILD_DIR)/, $(DEP_FILES:$(ROOT_PREFIX)/%=%))
VERBOSE ?= 0
ifeq ($(VERBOSE), 1)
QUITE :=
else
QUITE := @
endif

# 一些旧的 make 不支持 file 函数，需要 make 的时候指定 LINK_AT=0 make
LINK_AT ?= 1

# 表示下面的不是一个文件的名字，无论是否存在 all, clean, pre_build 这样的文件
# 还是要执行命令
# see: https://www.gnu.org/software/make/manual/html_node/Phony-Targets.html
.PHONY: all build clean pre_build

# 不要使用 make 预设置的规则
# see: https://www.gnu.org/software/make/manual/html_node/Suffix-Rules.html
.SUFFIXES:

all: pre_build $(OUT_ELF)
	$(info +POST-BUILD)
	$(QUITE) $(RUN_POST_SCRIPT) sdk

# 独立构建入口：打包及烧录由根目录脚本明确执行并检查返回值。
build: pre_build $(OUT_ELF)

$(OUT_ELF): | pre_build

pre_build:
	$(info +PRE-BUILD)
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../cpu/wl83/sdk_used_list.c -o ../../../../cpu/wl83/sdk_used_list.used
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../apps/common/movable/section.c -o ../../../../apps/common/movable/section.txt
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../cpu/wl83/sdk_ld.c -o ../../../../cpu/wl83/sdk.ld
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../cpu/wl83/tools/download.c -o $(POST_SCRIPT)
	$(QUITE) $(FIXBAT) $(POST_SCRIPT)
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../cpu/wl83/tools/isd_config_rule.c -o ../../../../cpu/wl83/tools/isd_config.ini
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -D__LD__ -E -P ../../../../cpu/wl83/tools/isd_config_rule_loader.c -o ../../../../cpu/wl83/tools/isd_config_loader.ini

clean:
	$(QUITE) $(RM) $(OUT_ELF)
	$(QUITE) $(RM) $(BUILD_DIR)



ifeq ($(LINK_AT), 1)
$(OUT_ELF): $(OBJS)
	$(info +LINK $@)
	$(shell $(MKDIR) $(@D))
	$(file >$(OBJ_FILE), $(OBJS))
	$(QUITE) $(LD) -o $(OUT_ELF) @$(OBJ_FILE) $(LFLAGS) $(LIBPATHS) $(LIBS)
else
$(OUT_ELF): $(OBJS)
	$(info +LINK $@)
	$(shell $(MKDIR) $(@D))
	$(QUITE) $(LD) -o $(OUT_ELF) $(OBJS) $(LFLAGS) $(LIBPATHS) $(LIBS)
endif


$(BUILD_DIR)/%.c.o : $(ROOT_PREFIX)/%.c
	$(info +CC $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/%.S.o : $(ROOT_PREFIX)/%.S
	$(info +AS $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/%.s.o : $(ROOT_PREFIX)/%.s
	$(info +AS $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CC) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/%.cpp.o : $(ROOT_PREFIX)/%.cpp
	$(info +CXX $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CXX) $(CXXFLAGS) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/%.cxx.o : $(ROOT_PREFIX)/%.cxx
	$(info +CXX $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CXX) $(CXXFLAGS) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

$(BUILD_DIR)/%.cc.o : $(ROOT_PREFIX)/%.cc
	$(info +CXX $<)
	$(QUITE) $(MKDIR) $(@D)
	$(QUITE) $(CXX) $(CXXFLAGS) $(CFLAGS) $(DEFINES) $(INCLUDES) -MMD -MF $(@:.o=.d) -c $< -o $@

-include $(DEP_FILES)
