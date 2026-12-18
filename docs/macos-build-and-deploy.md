[返回首页](../README.md)　/　Mac 图文教程　·　[日常命令](../tools/macos/README.md)　·　[硬件与引脚](hardware.md)

# 用 Mac 开发杰理 AC792N

拿到一块 **AC7922AF 6.2 英寸 AXS15260D 开发板**，先用彩条例子跑通工具链，再试 LVGL 硬件测试页。整个过程无需 Windows 虚拟机。

| 你想做什么 | 从哪一步开始 |
| --- | --- |
| 只想编译，手边没有开发板 | 做完第 1～3 步，看到 `output/` 下的完整镜像即可 |
| 把自己的改动写到开发板 | 完成第 4～5 步的 USB 配置和身份检查，再执行第 6 步 |
| 已有匹配板型的完整镜像 | 获取本仓库后直接看第 4 步。单独烧录不需要 Docker |
| 已经配好环境 | [命令速查](../tools/macos/README.md) |

> 实测环境为 Apple Silicon Mac、OrbStack 的 Docker 引擎和本仓库提供的 WL83 SDK V3.2.0 Beta。下面是实际终端截图，第四张展示服务版本不一致时如何排查。本次验证到两种固件编译打包、读取 USB 状态和离线测试，未在这台 Mac 改写板上固件。第 6～7 步给出上板操作和验收标准。

## 1. 准备 Mac

1. 打开「终端」。运行 `git --version`，若提示安装命令行开发工具，按系统提示完成安装，也可运行 `xcode-select --install`。
2. 运行 `python3 --version`。建议 Python 3.9 或更新版本。若命令不存在，可安装 [Python 的 macOS 版本](https://www.python.org/downloads/macos/)。脚本只用标准库。
3. 选择一个 Docker 环境。可按 [Docker Desktop 安装指南](https://docs.docker.com/desktop/setup/install/mac-install/) 下载对应 Apple Silicon 或 Intel 的版本，打开应用并等待引擎启动。已使用 [OrbStack](https://orbstack.dev/) 的电脑可直接使用其本机 Docker 引擎。
4. 执行以下命令，看到服务器版本号再继续。请使用本机 Docker 上下文，工程目录需能共享给 Docker。

```sh
docker version --format 'Docker Engine {{.Server.Version}}'
```

## 2. 克隆工程并校验 SDK

在准备放工程的目录打开终端，逐行执行。已有工程时只需进入根目录。使用 Git 克隆可以保留工具的执行权限和 SDK 原始行尾。

```sh
git -c core.autocrlf=false clone --branch main https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
python3 build.py --check-sdk
```

![图 1　Mac 终端核对 Git、Python、Docker 引擎及 10622 个 SDK 文件](images/mac-sdk.png)

看到 `SDK 39b494862: 10622 files verified` 说明这版 SDK 通过完整性校验。仓库已经包含 SDK，应用代码写在 `firmware/`。不要在 `sdk/` 里解压工具链或添加临时文件。截图中的本地目录名和版本号可以与你的不同。

## 3. 编译两种示例

### 先试彩条和触摸

```sh
python3 build.py --target test
```

首次运行会自动准备 Docker 镜像。需要联网访问 Docker Hub、Ubuntu 软件源和杰理的下载服务器。可以在终端看到 `compiler.tar.xz: OK` 和 `postbuild.tar.xz: OK`。完成后自动构建固件，后续命令会复用镜像和同一目标的中间文件。

![图 2　复用工具链编译 test，终端列出完整文件名、大小和 SHA-256](images/mac-test.png)

**检查结果**　最后两行应包含「已生成」和 SHA256。彩条镜像位于 `output/AC7922AF_DevKit_AXS15260D_v0.2_full.bin`。修改代码或构建时间变化可能导致哈希不同。失败时保留上一次的输出，务必核对本次成功提示。

### 再试默认的 LVGL 硬件测试页

```sh
python3 build.py
ls -1 output/
```

![图 3　hw_test 构建成功，两份完整镜像在 output 下并存](images/mac-hw.png)

默认镜像为 `output/AC7922AF_DevKit_HWTest_full.bin`。首次构建的链接阶段可能要等待一会儿。详情见终端提示的 `build.log`。只使用 `output/` 内对应板型的 `*_full.bin`，不要把中间文件 `app.bin` 当成完整镜像。

### 动手改一行

在 [firmware/app_main.c](../firmware/app_main.c) 搜索 `touch->pressed ? 0xfd20 : 0xffff`。这是触摸十字的前景色。把这行末尾的 `0xffff` 改为 `0x07e0`，保存后再次执行 `python3 build.py --target test`。上板后在最右侧深色条按下，十字应为橙色，松开后应变为绿色。若烧录了默认的硬件测试页，看不到这个改动。

## 4. 首次安装 USB 接管服务

只编译的读者可以停在上一步。烧录时，开发板进入下载模式，会枚举为 USB 大容量存储设备。Mac 使用系统级服务 `com.sila.ac792.wl83-capture` 接管核对过的端口。Docker 不接触 USB。

先查看 [安装脚本](../tools/macos/install_capture_service.sh) 和 [服务配置](../tools/macos/com.sila.ac792.wl83-capture.plist)。下面第一行需要管理员权限，输入密码时终端不会回显。只在首次安装或确认需要更新此服务时执行。日常构建和烧录均无需 sudo。

```sh
sudo ./tools/macos/install_capture_service.sh
./tools/macos/install_capture_service.sh status
```

检查四项是否都是 `yes`。

```text
helper_installed=yes plist_installed=yes service_running=yes sha_match=yes
```

若 macOS 拦截了工具，请先核对 Git 来源、文件权限和程序签名。随附的 `autoflash_cli` 为通用程序，arm64 使用本地签名，x86_64 部分未签名。Intel Mac 的 USB 操作尚未实测。

## 5. 核对要写入的板卡

用能传输数据的 USB-C 线连接一块目标开发板，保持正常运行，USB 由 macOS 管理。请先断开其他开发板。

```sh
python3 tools/macos/flash_devkit_mac.py status
```

| 状态字段 | 预期值 |
| --- | --- |
| `capture_service_ready` | `true`，接管服务正在运行并支持所需协议 |
| `capture_helper_matches` | `true`，已安装程序与仓库内程序完全一致 |
| `autoflash.devices` | 仅一块目标板，确认 `serial_number` 或 `device_id` 与实物对应 |
| `wl83_boot_devices` | `[]`，尚无其他下载设备 |

**排错示例**　下面这台 Mac 能识别一块板，但 `sha_match=no`、`capture_helper_matches=false`。仅看服务在运行会遗漏版本差异。新的一键命令会在触发下载前停止。先查明已有服务的来源，若其他工程正在使用它，请先协调版本；确认允许替换后再按第 4 步安装并重新检查。截图筛除了设备标识，实际核对请使用上方完整命令。

![图 4　已有接管服务正在运行，但与仓库版本不同，需先处理](images/mac-service.png)

## 6. 编译并自动烧录

> **将覆盖板上原有内容。** 先确认板型、设备身份、固件目标和重要数据的备份。下列两条命令选一条执行。保持供电与 USB 连接稳定，等待回读、复位和日志采集结束。

**彩条与触摸**（包括第 3 步改过的触点颜色）

```sh
python3 build.py --target test --flash
```

**LVGL 硬件测试页**

```sh
python3 build.py --flash
```

还可以在命令末尾加 `--device` 和刚核对的序列号或 device_id。指定身份后仍需只接一块板。脚本在编译和 SDK 复检通过后才调用原生工具；它会检查接管服务、唯一控制器与已有下载口，按序列号控制板载 CH32，匹配同一 Hub 的唯一 WL83 下载口，再执行整片备份、写入、逐字节回读、复位并采集 15 秒串口。

### 已有完整镜像时单独写入

仅在第 4、5 步检查均通过、确认文件来源和板型后使用。此命令不会重新编译，也不会替你选择最新文件。自动模式不要指定 `--location-id`，不要用 `--no-ch32` 跳过身份匹配。

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin --logs-sec 15
```

## 7. 分别确认写入和启动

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
| 找不到 docker 或无法连接引擎 | 启动 Docker 应用，执行 `docker context ls` 核对本机引擎和第 1 步的版本命令 |
| 首次构建下载失败 | 查看出错阶段。检查基础镜像、Ubuntu 软件源和杰理官方包的网络可达性。若出现 SHA-256 不符，请停止并核验源文件 |
| `exec format error` | 使用能运行 linux/amd64 镜像的本机引擎。在 Apple Silicon 上检查 x86_64 模拟是否正常 |
| `Mounts denied` 或找不到目录 | 确认工程目录已共享给本机 Docker。路径中不要使用冒号 |
| 链接失败或内存不足 | 查看日志，增加 Docker 可用内存或改用 `python3 build.py -j 4` |
| SDK 报 `missing`、`modified`、`extra` | 按提示检查文件。保留自己的修改，再在新目录按第 2 步克隆。不要重写清单 |
| `capture_service_ready` 为 `false` | 检查第 4 步的四项状态，确认版本是否一致 |
| 设备列表为空 | 更换数据线，检查系统配件连接许可和是否有其他程序占用 USB |
| 找不到唯一下载口 | 断开其他开发板，核对目标 CH32 的序列号和 USB 连接，再运行 `status` |
| 提示接管请求已存在 | 确认是否有其他烧录进程。等待其结束后再试，避免在写入途中清除锁文件 |
| 校验成功但未亮屏 | 确认镜像和屏幕型号、是否跳过复位。延长日志采集，查找首帧、背光和触摸初始化信息 |

### 卸载服务

确认没有烧录任务后执行。请自行保管原有备份。

```sh
sudo ./tools/macos/install_capture_service.sh uninstall
```

## 附录 · 构建环境与离线验证

[Dockerfile](../tools/macos/docker/Dockerfile) 使用 Ubuntu 22.04 和杰理发布的 Linux x86_64 工具。下载地址来自 [官方 SDK 初始化脚本](../sdk/init_env.sh) 对应的版本化文件。构建时先校验两个压缩包的 SHA-256，再解压到容器，工具仍沿用原厂许可。

| 工具 | 固定版本 | 用途 |
| --- | --- | --- |
| Linux Toolchains | 20260730.1 | PI32v2 编译、链接、分段提取 |
| Linux Post Build Tools | 20261215.1 | 仅使用 isd_download 的离线打包功能 |

[Mac 构建入口](../tools/macos/docker_build.py) 根据 Dockerfile 内容选择镜像标签。编译时容器不联网，源码和 SDK 以只读方式挂载，只有目标工作目录可写。写入前的 Flash 备份不会挂进容器。两种目标使用当前 SDK 的常规段布局；若自行改用 LZ4 布局，需要额外适配打包工具。

无需接板即可执行以下测试。它们验证构建保护、USB 设备匹配等逻辑。实际显示、触摸和外设仍需上板验证。

```sh
python3 -X utf8 -m unittest discover -s tests -v
```
