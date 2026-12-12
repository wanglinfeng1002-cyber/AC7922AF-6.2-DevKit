[返回首页](../../README.md)　/　macOS 命令速查　·　[首次安装与排错](../../docs/macos-build-and-deploy.md)

# macOS 烧录命令速查

适用于配备 CH32 AutoFlash 的 6.2 英寸 AC7922AF 开发板。以下命令在**仓库根目录**运行。首次使用请先按 [完整指南](../../docs/macos-build-and-deploy.md) 安装 USB 接管服务并准备镜像。

## 检查连接

```sh
./tools/macos/install_capture_service.sh status
python3 tools/macos/flash_devkit_mac.py status
```

确认服务已就绪、仅连接目标板、序列号符合预期且没有其他 WL83 下载设备。请勿在自动模式下手动指定下载端口。

## 写入硬件测试镜像

> **会覆盖设备上的数据。** 核对镜像来源及板型后再执行。写入期间不要断电或拔线。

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
| [flash_devkit_mac.py](flash_devkit_mac.py) | 命令入口，协调设备识别、备份、写入、校验与复位 |
| `autoflash_cli` | 枚举和控制 CH32，读取 PB6 串口日志 |
| `jl_host_probe` | 提供指定物理端口的 USB 接管服务 |
| `jl_legacy_probe` | 备份、写入与回读校验 |
| [install_capture_service.sh](install_capture_service.sh) · [服务配置](com.sila.ac792.wl83-capture.plist) | 管理系统级 LaunchDaemon |

查看全部参数可运行 `python3 tools/macos/flash_devkit_mac.py flash --help`。
