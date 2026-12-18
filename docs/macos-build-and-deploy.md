[返回首页](../README.md)　/　macOS 烧录　·　[Windows 编译](windows-build.md)　·　[命令速查](../tools/macos/README.md)

# 在 Mac 上烧录与调试

Mac 可以直接完成 SDK 校验、离线测试、烧录、复位和串口采集。编译固件使用 Windows 或 Windows 虚拟机。仓库内的 PI32 编译器和打包工具是 Windows 可执行文件。

| 已有条件 | 下一步 |
| --- | --- |
| 已有本开发板的 `*_full.bin` | 从下方第 1 步开始，准备仓库和烧录服务 |
| 只有源码 | 先按 [Windows 构建指南](windows-build.md) 生成镜像，复制到 Mac 的 `output/` |
| 已经安装服务并确认过板型 | 查看 [日常命令速查](../tools/macos/README.md) |

## 1. 准备工程和镜像

建议使用 macOS 13 或更高版本。随附的三个原生工具均包含 Apple Silicon 和 Intel 架构。烧录脚本需要 Python 3，无需第三方 Python 包。

首次获取工程时执行以下命令。已有工程可直接进入仓库根目录。

```sh
git -c core.autocrlf=false clone --branch productivity/mac-wireless-extended-display https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
```

先做离线校验，无需连接板卡。

```sh
python3 --version
python3 build.py --check-sdk
python3 -X utf8 -m unittest discover -s tests -v
```

在根目录执行 `mkdir -p output`，将编译生成的镜像放入其中。下文以 `output/AC7922AF_DevKit_HWTest_full.bin` 为例。跨机器复制时，可用 `shasum -a 256 output/*_full.bin` 对照构建机上的哈希。

## 2. 首次安装 USB 接管服务

进入下载模式后，WL83 会枚举为 USB 大容量存储设备。为让烧录工具访问目标端口，安装脚本会在系统目录中安装 `com.sila.ac792.wl83-capture` 后台服务，需要管理员权限。可先查看 [安装脚本](../tools/macos/install_capture_service.sh) 和 [服务配置](../tools/macos/com.sila.ac792.wl83-capture.plist)。

```sh
sudo ./tools/macos/install_capture_service.sh
./tools/macos/install_capture_service.sh status
```

预期四项均为 `yes`。

```text
helper_installed=yes plist_installed=yes service_running=yes sha_match=yes
```

如果系统拦截下载的程序，请先核对仓库来源与版本。浏览器 ZIP 解压后缺少可执行权限时，建议重新通过 Git 克隆，保留仓库内的文件权限。

## 3. 核对目标板

用可传输数据的 Type-C 线直接连接目标开发板。虚拟机只负责编译，USB 设备留给 macOS。

```sh
python3 tools/macos/flash_devkit_mac.py status
```

| 状态字段 | 自动烧录前应看到 |
| --- | --- |
| `capture_service_ready` | `true` |
| `autoflash.devices` | 一块目标板，核对其 `serial_number` 或 `device_id` |
| `wl83_boot_devices` | 板卡正常运行时应为空，避免混入已经处于下载模式的其他设备 |

> **多板环境请先断开非目标板。** 自动模式下不要传入 `--location-id`。当前脚本会优先采用显式端口，无法保证该端口与选中的 CH32 位于同一 Hub。设备身份有疑问时请停止操作。

## 4. 写入固件

确认镜像来自本开发板的构建输出。脚本接受多种产品头，格式检查通过也需要核对板型。写入会覆盖原有数据，操作过程中保持供电和 USB 连接稳定。

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin
```

自动模式依次检查镜像和 Loader，控制 CH32 进入下载模式，匹配同一 Hub 下的 `WL83UBOOT1.00`，备份原 Flash，写入并回读，随后复位并打印约 6 秒的开机日志。

| 可选参数 | 用途 |
| --- | --- |
| `--device` | 按 `status` 返回的序列号或设备 ID 选择 CH32 |
| `--logs-sec 15` | 将复位后的日志采集延长到 15 秒。设为 0 则跳过 |
| `--no-reboot` | 回读完成后暂不自动复位，也不会自动采集开机日志 |
| `--backup-dir` | 指定本机备份目录，默认位于 `.build/mac-flash/` |

**无 CH32 的硬件**需使用对应的手动下载流程。工具的 `--no-ch32` 模式不会执行 CH32 身份匹配、复位或串口采集。带板载 CH32 的开发板如遇匹配失败，请先排查连接和设备身份。

## 5. 分别确认写入和启动

1. **写入校验**　查看终端和 `flash.log` 中的 `FLASH_VERIFY_OK`，确认脚本正常结束，且备份文件为 16 MiB。
2. **启动检查**　硬件测试固件应显示 LVGL 测试页，串口出现 `[HW_TEST]` 日志。彩条示例应显示八色彩条，串口出现 `[LCD] 首帧已扫描`。
3. **交互检查**　点击四角并拖动，按 [首页的检查表](../README.md) 测试外设。脚本只打印开机日志，需人工确认显示和触摸。

单独查看 PB6 串口（115200 8N1）可运行以下命令。

```sh
python3 tools/macos/flash_devkit_mac.py logs --seconds 15
```

### 写前备份

默认每次写入创建一个按时间命名的目录。回读成功并核对备份大小后，脚本写入 `SHA256SUMS`。

```text
.build/mac-flash/flash-YYYYMMDD-HHMMSS/
├── flash-before.bin    # 写入前的 16 MiB 整片备份
├── flash.log           # 备份、写入与校验日志
└── SHA256SUMS          # 备份文件的 SHA-256
```

备份可能含 Wi-Fi 凭据、配网信息和设备参数。请保留在本机，勿附到公开问题单。需要反馈问题时，只截取相关日志并遮盖序列号等信息。

## 排查常见问题

| 现象 | 优先检查 |
| --- | --- |
| `capture_service_ready` 为 `false` | 检查第 2 步的四项状态。若服务版本与当前仓库不一致，重新安装 |
| 设备列表为空 | 更换数据线，检查系统配件连接许可和虚拟机 USB 接管设置 |
| 找不到唯一下载口 | 断开其他开发板，核对目标 CH32 的序列号和 USB 连接，再运行 `status` |
| 提示接管请求已存在 | 确认是否有其他烧录进程。等待其结束后再试，避免在写入途中清除锁文件 |
| 校验成功但未亮屏 | 确认镜像和屏幕型号、是否跳过复位。延长日志采集，查找首帧、背光和触摸初始化信息 |

### 卸载服务

确认没有烧录任务后执行。请自行保管原有备份。

```sh
sudo ./tools/macos/install_capture_service.sh uninstall
```

## 附录 · Linux 容器构建的适配范围

[参考 Dockerfile](../tools/macos/docker/Dockerfile) 只准备 `linux/amd64` 运行环境。直接构建这个容器不会生成固件。若使用 OrbStack 或 Docker Desktop 研究移植，可以从下列命令开始。

```sh
docker build --platform linux/amd64 -t ac7922af-devkit-bsp:ubuntu22.04 tools/macos/docker
```

- 另行准备杰理 Linux x86_64 编译器和后处理工具，包括 `isd_download`、`lz4_packet`、`fw_add`、`ufw_maker`。参考镜像设置了 `/opt/jieli/common/bin` 和 `/opt/jieli/pi32v2/bin` 路径。
- [构建脚本](../build.py)、[产测 Makefile](../firmware/codex_pet/board/wl83/Makefile) 和 [彩条 Makefile](../firmware/Makefile) 仍依赖 Windows 平台和工具名。移植时需适配编译、链接、镜像提取和离线打包。容器只做构建，无需映射 USB。
- LTO 链接时可使用 `--ulimit nofile=16384:16384`，内存不足时降低并行度。保留 `hw_test` 的 16 MiB Flash 配置，对照 `check_product_partitions()` 检查 VM、BTIF 和 PETA 分区。
- 核对最终 INI 中的 `VID`、`FORCE_4K_ALIGN` 和 `NEED_RESERVED_4K` 是否仍属于预期配置节，留意独立的方括号注释。移植后的镜像需重新验证启动与外设。
