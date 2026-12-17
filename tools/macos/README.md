[返回首页](../../README.md)　/　macOS 命令速查　·　[首次安装与排错](../../docs/macos-build-and-deploy.md)

# macOS 编译与烧录命令速查

适用于配备 CH32 AutoFlash 的 6.2 英寸 AC7922AF 开发板。以下命令在**仓库根目录**运行。首次使用请先按 [完整指南](../../docs/macos-build-and-deploy.md) 安装 USB 接管服务并准备镜像。

## 只编译

打开 Docker Desktop 或 OrbStack。首次构建自动准备经过 SHA-256 校验的杰理 Linux 工具链。两种目标分别生成在 `output/`，无需 USB 或 Windows 环境。

| 只编译 | 功能 |
| --- | --- |
| `python3 build.py --target test` | 彩条和触摸 |
| `python3 build.py` | LVGL 硬件测试页 |
| `python3 build.py --check-sdk` | 只检查 SDK，无需 Docker |

## 检查连接

```sh
./tools/macos/install_capture_service.sh status
python3 tools/macos/flash_devkit_mac.py status
```

确认服务四项均为 yes、仅连接目标板、序列号符合预期且没有其他 WL83 下载设备。请勿在自动模式下手动指定下载端口。

## 编译并写入

> **会覆盖设备上的数据。** 核对镜像来源及板型后再执行。写入期间不要断电或拔线。

按目标选一条，写入后采集 15 秒串口日志。

| 编译并烧录 | 功能 |
| --- | --- |
| `python3 build.py --target test --flash` | 彩条和触摸 |
| `python3 build.py --flash` | LVGL 硬件测试页 |

## 已有硬件测试镜像时直接写入

确认文件为本开发板的完整镜像且已完成上面的检查。

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin
```

回读成功后，检查实际画面和串口日志。写前备份位于 `.build/mac-flash/flash-时间戳/`，请在本机妥善保管。

## 读取串口或单独复位

```sh
python3 tools/macos/flash_devkit_mac.py logs --seconds 10
```

以下命令会给目标板断电复位。

```sh
python3 tools/macos/flash_devkit_mac.py reset
```

| 文件 | 作用 |
| --- | --- |
| [docker_build.py](docker_build.py) | 管理 Docker 构建环境、隔离工具和构建日志 |
| [flash_devkit_mac.py](flash_devkit_mac.py) | 命令入口，协调设备识别、备份、写入、校验与复位 |
| `autoflash_cli` | 枚举和控制 CH32，读取 PB6 串口日志 |
| `jl_host_probe` | 提供指定物理端口的 USB 接管服务 |
| `jl_legacy_probe` | 备份、写入与回读校验 |
| [install_capture_service.sh](install_capture_service.sh) · [服务配置](com.sila.ac792.wl83-capture.plist) | 管理系统级 LaunchDaemon |

查看全部参数可运行 `python3 tools/macos/flash_devkit_mac.py flash --help`。
