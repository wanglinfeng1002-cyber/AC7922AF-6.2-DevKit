# macOS 免按键自动烧录工具（Universal: Apple Silicon + Intel）

> 📘 完整版 **macOS 编译环境搭建（Docker / Windows 虚拟机）+ 部署烧录 + 排障指南** 请看：[docs/macos-build-and-deploy.md](../../docs/macos-build-and-deploy.md)

适用硬件：带板载 CH32 AutoFlash（或手工按 `BOOT/UPDATE`）的 **AC7922AF 6.2 寸 DevKit**（WL83）。  
系统要求：**macOS 13 Ventura 及以上**，内置通用二进制（`arm64` + `x86_64`），仅依赖 macOS 自带 `python3`，无需安装 Homebrew、`libusb`、`hidapi` 或第三方 Python 包。

---

## 目录组件

| 文件 | 作用 |
| --- | --- |
| `autoflash_cli` | 控制板载 CH32 AutoFlash（枚举、进 BOOT、断电复位、读 PB6 UART 日志） |
| `jl_host_probe` | 后台特权 USB 接管服务程序，仅在烧录瞬间按指定物理端口接管 `4c4a:2942 (WL83UBOOT1.00)`，避免被 macOS Mass Storage 驱动占用 |
| `jl_legacy_probe` | 原生 WL83 USB 烧录器（写入前整片 16 MiB 备份 + 差量擦写 + 逐字节回读 `FLASH_VERIFY_OK`） |
| `com.sila.ac792.wl83-capture.plist` | macOS `LaunchDaemon` 配置文件 |
| `install_capture_service.sh` | 一键安装 / 卸载 / 查看 USB 接管服务脚本 |
| `flash_devkit_mac.py` | 一键自动烧录与串口日志 CLI 入口 |

---

## 一、首次部署（只需一次）

1. 如果仓库是通过浏览器下载 ZIP 解压的，先移除 macOS 隔离属性（通过 `git clone` 获取通常无需此步）：

```sh
xattr -dr com.apple.quarantine tools/macos
```

2. 安装特权 USB 接管服务（需要输入本机管理员密码）：

```sh
sudo ./tools/macos/install_capture_service.sh
```

> 该服务仅在烧录脚本向 `/tmp/com.sila.ac792.wl83-capture.port-v2.request` 写入目标物理端口时才按需接管 `4c4a:2942 (WL83UBOOT1.00)`，不会影响其它 USB 设备或 U 盘。

3. 检查设备与服务状态：

```sh
python3 tools/macos/flash_devkit_mac.py status
```

确认 `"capture_service_ready": true`，且 `autoflash.devices` 中能看到目标板。

---

## 二、日常自动烧录与调试命令

### 1. 一键自动进 BOOT → 备份 → 烧录 → 校验 → 重启 → 看开机日志

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin
```

常用参数：
- 多块板同时接入时，指定 CH32 设备序列号或 `device_id`：
  ```sh
  python3 tools/macos/flash_devkit_mac.py flash <固件.bin> --device AF-XXXXXXXXXXXXXXXXXXXXXXXX
  ```
- 若空片或无 CH32，需手工按住 `BOOT/UPDATE` 键上电进入下载模式：
  ```sh
  python3 tools/macos/flash_devkit_mac.py flash <固件.bin> --no-ch32
  ```
- 烧录后跳过自动看日志或延长打印时间：
  `--logs-sec 0` 或 `--logs-sec 15`；烧录后不自动复位：`--no-reboot`。

### 2. 单独复位或查看 UART 日志

```sh
# 通过 CH32 断电复位重启设备
python3 tools/macos/flash_devkit_mac.py reset

# 持续读取 PB6 115200 串口日志（默认 5 秒）
python3 tools/macos/flash_devkit_mac.py logs --seconds 10
```

---

## 三、备份安全与卸载服务

- 每次烧录前，工具都会自动把板上原有的完整 16 MiB Flash 备份到 `.build/mac-flash/flash-<时间戳>/flash-before.bin` 并生成 `SHA256SUMS`。该备份可能包含设备原有的 Wi-Fi 凭据或 VM 参数，**请妥善本地保管，不要公开上传**。
- 如不再使用，可随时卸载系统 USB 接管服务：

```sh
sudo ./tools/macos/install_capture_service.sh uninstall
```
