# macOS 编译与部署完整指南

本文档面向使用 **Mac（Apple Silicon M 系列 / Intel）** 的开发者，说明如何在 macOS 上完成 **AC7922AF 6.2 寸触摸屏开发板** 固件的**校验、编译、自动烧录部署及串口日志排障**。

---

## 一、整体架构：编译与烧录分离

杰理官方目前仅发布 **Windows（`.exe`）** 与 **Linux（`x86_64`）** 版本的 PI32v2 编译/封装工具链，尚未提供原生 macOS 编译器，因此 macOS 下的推荐工作流为**编译与烧录分离**：

| 环节 | 运行环境 | 使用工具 | 说明 |
| --- | --- | --- | --- |
| **代码检查 / 离线回归** | macOS 原生 | `python3` | 直接运行 SDK 完整性校验与单元测试，零额外依赖 |
| **固件编译 & 打包** | Windows（虚拟机/构建机）**或** macOS `linux/amd64` 容器 | 仓库内置 `tools/pi32/`（Windows）或杰理 Linux `x86_64` 工具链（Docker/OrbStack） | 容器内仅负责编译与 `-package-only` 离线封装，**不映射 USB** |
| **自动烧录 & 串口日志** | macOS 原生（Universal `arm64 + x86_64`） | `tools/macos/`（`flash_devkit_mac.py`、`autoflash_cli`、`jl_host_probe`、`jl_legacy_probe`） | 免按 `BOOT/UPDATE` 键自动进下载模式、16 MiB 写前备份、逐字节回读并输出 `PB6` 日志 |

---

## 二、在 macOS 上校验代码与编译固件

### 1. macOS 原生离线校验（无需虚拟机或 Docker）

每次修改源码或拉取仓库后，可直接在 macOS 终端校验官方 SDK 与回归约束：

```sh
# 校验 sdk/ 下 10,622 个官方 WL83 SDK V3.2.0 文件 SHA-256 与清单一致性
python3 build.py --check-sdk

# 运行宿主离线单元测试（包含构建守卫、产测逻辑与 macOS 烧录工具回归）
python3 -X utf8 -m unittest discover -s tests -v
```

---

### 2. 编译方式选择

#### 方案 A：开箱即用（Windows 虚拟机 / 构建机编译 + macOS 一键烧录，推荐）

本仓库已自带完整的 Windows PI32 编译工具链（`tools/pi32/`）与离线打包脚本（`build.py`），**无需单独安装杰理工具链**。在 Parallels / VMware / 局域网 Windows 构建机中指向同一份仓库目录执行：

```powershell
# 编译默认硬件全功能产测固件 -> output\AC7922AF_DevKit_HWTest_full.bin
python build.py

# 或编译最小彩条与触摸点亮示例 -> output\AC7922AF_DevKit_AXS15260D_v0.2_full.bin
python build.py --target test
```

编译完成后，直接回到 macOS 终端执行 `python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin` 即可完成自动烧录与日志验收。

---

#### 方案 B：纯 macOS 本机使用 Docker / OrbStack (`linux/amd64`) 编译

如果需要在不依赖 Windows 的情况下纯在 Mac 上交叉编译，可通过 **OrbStack**（Apple Silicon 推荐，x86_64 模拟速度快）或开启 Rosetta 2 的 **Docker Desktop** 运行 `linux/amd64` Ubuntu 22.04 容器：

1. **构建基础编译容器镜像**：

   仓库已提供参考 [Dockerfile](../tools/macos/docker/Dockerfile)，包含杰理编译器及 `isd_download` 所需的 `x86_64` 运行库：

   ```sh
   docker build --platform linux/amd64 -t ac7922af-devkit-bsp:ubuntu22.04 tools/macos/docker
   ```

2. **准备杰理官方 Linux 工具链与后处理工具**（需向杰理原厂/SDK 渠道获取）：
   - **Linux `x86_64` 编译工具链**（挂载至容器 `/opt/jieli:ro`）：目录内须包含 `common/bin/clang` 与 `pi32v2/bin/`；
   - **Linux 原生后处理工具**：`isd_download`、`lz4_packet`、`fw_add`、`ufw_maker`（对应 `sdk/cpu/wl83/tools/*.exe` 的 Linux ELF 版本）。

3. **适配编译脚本与容器运行注意事项**：
   - **重要说明**：当前仓库根目录的 [build.py](../build.py) 与 [Makefile](../firmware/codex_pet/board/wl83/Makefile) 默认锁定随包 Windows `.exe` 工具链（含 `ifneq ($(OS),Windows_NT)` 保护）。若要全部在 Linux 容器内直接编出镜像，需按 Linux 工具链路径（`/opt/jieli/pi32v2/bin`）及无 `.exe` 后缀适配 `Makefile` 与后处理调用，并注意以下 4 项工程硬约束：
     1. **平台与文件描述符上限**：启动容器时必须带 `--platform linux/amd64 --ulimit nofile=16384:16384`（LTO 链接大量静态库和目标文件时默认 `nofile` 可能不足）；
     2. **LTO 内存与并行**：若容器分配内存较小，可适当调小 `-j` 并行度（如 `-j4`）；
     3. **分区一致性**：默认硬件产测目标（`hw_test`）须保留 16 MiB Flash 分区配置：`FLASH_SIZE=16M`、`PID=AC792N_STORY`、`VM_ADR=0xC00000 (40K)`、`BTIF_ADR=0xC0A000 (0x1000)`、`PETA_ADR=0xC10000 (0x3E0000)`；
     4. **离线封装日志提示**：在容器内执行 `isd_download ... -package-only -output-bin ...` 时，日志中可能打印 `Device Offline`，这属于离线拼包正常行为（容器内不访问 USB 硬件，实际烧录由 macOS 宿主机端执行）。

---

## 三、macOS 烧录环境首次部署

仓库 `tools/macos/` 内所有二进制均已编译为 **Universal Binary（同时原生支持 Apple Silicon `arm64` 与 Intel `x86_64`）**，且**只依赖 macOS 系统自带框架与 `/usr/bin/python3`**，无需安装 Homebrew、`libusb`、`hidapi` 或创建 Python 虚拟环境。

### 第 1 步：获取仓库并检查 Gatekeeper 隔离属性

- 通过 Git 克隆（推荐）：
  ```sh
  git clone https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
  cd AC7922AF-6.2-DevKit
  ```
- 如果你是从浏览器直接下载 `.zip` 压缩包解压的，首次运行前需先清除 macOS 下载隔离属性（`com.apple.quarantine`）：
  ```sh
  xattr -dr com.apple.quarantine tools/macos
  ```
- 可选校验本地二进制架构与原生签名：
  ```sh
  file tools/macos/autoflash_cli tools/macos/jl_host_probe tools/macos/jl_legacy_probe
  codesign --verify --strict tools/macos/jl_host_probe tools/macos/jl_legacy_probe
  ```

### 第 2 步：安装后台 USB 接管服务（每台 Mac 只需执行一次）

**为什么要装这个服务？**  
WL83 芯片进入 `WL83UBOOT1.00`（`VID:PID = 4c4a:2942`）下载模式时，会枚举为一个标准 USB Mass Storage 设备；macOS 系统内核驱动 `IOUSBMassStorageDriver` 会自动抢占该接口，导致普通用户态烧录工具无法直接下发 SCSI 烧写命令。

仓库提供的特权服务 `com.sila.ac792.wl83-capture` 仅在烧录瞬间按指定物理 USB 端口接管 `4c4a:2942`，**不会影响任何普通 U 盘、移动硬盘或其他 USB 设备**。

在仓库根目录执行安装（需输入本机管理员密码）：

```sh
sudo ./tools/macos/install_capture_service.sh
```

验证安装状态：

```sh
./tools/macos/install_capture_service.sh status
```

预期输出 `helper_installed=yes plist_installed=yes service_running=yes sha_match=yes`。

### 第 3 步：接入开发板并检查连接状态

1. 用**带数据传输功能**的 Type-C 数据线连接开发板与 Mac（请勿使用纯充电线）。
2. 若 Apple Silicon Mac 弹出**「允许配件连接」**系统提示，请点击**允许**。
3. 若本机正在运行 Parallels / VMware / VirtualBox 等虚拟机，请确认虚拟机**没有设置自动劫持该 USB 设备**（`1a86:fe07` 或 `4c4a:2942`）。
4. 运行状态检测：

```sh
python3 tools/macos/flash_devkit_mac.py status
```

正常输出示例：

```json
{
  "capture_service_ready": true,
  "autoflash": {
    "ok": true,
    "count": 1,
    "devices": [
      {
        "device_id": "dev_xxxxxxxxxxxx",
        "serial_number": "AF-XXXXXXXXXXXXXXXXXXXXXXXX",
        "target_download_verified": false
      }
    ]
  },
  "wl83_boot_devices": []
}
```

只要 `"capture_service_ready": true` 且 `autoflash.devices` 中能看到目标设备，说明部署已就绪。

---

## 四、macOS 日常烧录与调试操作

### 1. 一键全自动烧录（免按任何按键）

```sh
python3 tools/macos/flash_devkit_mac.py flash <固件.bin>
```

例如烧录默认硬件测试固件：

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin
```

工具会自动按以下安全顺序执行：
1. 校验目标 `.bin` 大小（4 KiB 对齐、`<= 16 MiB`）、产品头及 `sdk/cpu/wl83/tools/wl83loader.bin`（`36,032` 字节）；
2. 控制板载 CH32 AutoFlash 触发时序进入 `WL83UBOOT1.00`，并核对**同一物理 USB Hub** 下唯一对应的下载口 `locationID`；
3. 按需激活该端口 USB 接管后，先读出并保存整片 **16 MiB 写前备份**，再执行**差量擦写**与**逐字节回读校验**（日志须出现 `FLASH_VERIFY_OK`）；
4. 自动通过 CH32 断电复位重启新固件，并默认连续采集 **6 秒** `PB6 (115200 8N1)` 开机串口日志直接输出到终端。

常用参数：
- `--logs-sec 0`：烧录重启后跳过打印串口日志（`--logs-sec 15` 可延长至 15 秒）；
- `--no-reboot`：烧录校验完后暂不复位；
- `--backup-dir <目录>`：自定义备份与日志保存位置（默认为 `.build/mac-flash/`）。

### 2. 多块开发板同时接入时的隔离烧录

当同一台 Mac 上插了多块开发板时，工具会主动拒绝模糊操作。先运行 `status` 查出目标板的序列号或 `device_id`，再通过 `--device` 指定：

```sh
python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin --device AF-XXXXXXXXXXXXXXXXXXXXXXXX
```

### 3. 空片或手动按 `BOOT/UPDATE` 键进入下载模式

如果主控 Flash 为空片且未启用 CH32，或者需要手工进入下载模式：
1. 断开开发板 USB 供电；
2. 按住板载 `BOOT/UPDATE` 按键不松，重新接入 Type-C 数据线；
3. 运行：
   ```sh
   python3 tools/macos/flash_devkit_mac.py flash output/AC7922AF_DevKit_HWTest_full.bin --no-ch32
   ```
4. 看到工具识别到 `WL83UBOOT1.00` 并开始备份/烧录后，松开按键（工具内部会先确认 `SPI_CS` 释放稳定再启动备份）；烧录完成后重新上电即可运行。

### 4. 单独复位与持续读取串口日志

```sh
# 正常断电复位重启开发板
python3 tools/macos/flash_devkit_mac.py reset

# 持续读取 PB6 (115200 8N1) 串口输出（默认 5 秒，可通过 --seconds 指定）
python3 tools/macos/flash_devkit_mac.py logs --seconds 15
```

### 5. 写前备份与隐私安全

每次烧录前，工具都会自动把原芯片里的完整 16 MiB 数据保存到：

```text
.build/mac-flash/flash-YYYYMMDD-HHMMSS/
├── flash-before.bin    # 16 MiB 写前整片备份
├── flash.log           # 备份、擦写与回读详细日志
└── SHA256SUMS          # 备份文件 SHA-256 校验值
```

> [!CAUTION]
> `flash-before.bin` 为整片 Flash 原始镜像，可能包含板卡原有的 Wi-Fi 密码、配网信息或授权区数据，**仅限本机备份留存，严禁公开上传或外传**。

---

## 五、常见问题与卸载

| 现象 | 排查与处理 |
| --- | --- |
| 提示 `macOS USB 接管服务未安装或版本过旧` | 在仓库根目录重新执行 `sudo ./tools/macos/install_capture_service.sh` |
| 提示 `无法打开“autoflash_cli”/“jl_legacy_probe”，因为无法验证开发者` | 浏览器下载的压缩包带有隔离属性，执行 `xattr -dr com.apple.quarantine tools/macos` 即可 |
| 插板后 `autoflash.devices` 为空或一直等不到 `WL83UBOOT1.00` | 更换支持数据传输的 USB-C 线；检查是否插在供电不足的扩展坞上；关闭虚拟机的 USB 自动接管 |
| 提示 `已有其它烧录任务正在运行` / `检测到残留接管请求` | 先结束另一个仍在运行的烧录进程；若确认无任何烧录任务，可执行 `rm -f /tmp/com.sila.ac792.wl83-capture.port-v2.*` 清理残留锁文件后重试 |
| 烧录日志出现 `FLASH_VERIFY_OK` 但屏幕未亮 | 确认所刷固件是否匹配 6.2 寸 `AXS15260D`（`AC792N_STORY`），并通过 `python3 tools/macos/flash_devkit_mac.py logs --seconds 10` 查看冷启动串口日志 |

### 卸载后台 USB 接管服务

不再使用本工具时，可执行以下命令彻底移除后台守护进程与二进制：

```sh
sudo ./tools/macos/install_capture_service.sh uninstall
```
