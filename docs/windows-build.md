[返回首页](../README.md)　/　Windows 编译　·　[macOS 烧录](macos-build-and-deploy.md)　·　[引脚表](hardware.md)

# Windows 编译与镜像选择

首次使用建议在较短、无空格的路径下克隆工程，例如 `C:\dev`。下文使用 PowerShell。工程已经包含 [PI32 工具链](../tools/pi32/bin) 和 SDK，无需另外下载编译器。

## 先检查环境

安装 Git 和 Python 3，建议使用 Python 3.10 或更高版本。在 PowerShell 确认以下命令能输出版本号。

```powershell
git --version
python --version
```

如果 `python` 打开了应用商店或找不到命令，请先把 Python 加入 PATH。即使用 `build.bat` 启动，Makefile 创建目录时也会调用 `python`。

## 获取与校验

已有源码可直接在项目根目录执行最后一条命令。首次克隆时使用单次 Git 参数保留原始换行，不改变其他仓库的设置。

```powershell
git -c core.autocrlf=false clone --branch productivity/mac-wireless-extended-display https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit
python build.py --check-sdk
```

成功时显示 `SDK 39b494862: 10622 files verified`。校验会检查文件内容和目录结构，向 `sdk/` 复制额外文件也会触发报错。

## 选择目标

| 目标 | 命令 |
| --- | --- |
| Mac 无线扩展副屏（默认） | `python build.py` |
| 带 LVGL 的硬件测试页 | `python build.py --target hw_test` |
| 最小屏幕与触摸示例 | `python build.py --target test` |

生成的镜像按目标分别保存，以下路径均相对仓库根目录。

```text
output/
├── AC7922AF_DevKit_MacDisplay_full.bin   # mac_display
├── AC7922AF_DevKit_HWTest_full.bin           # hw_test
└── AC7922AF_DevKit_AXS15260D_v0.2_full.bin   # test
```

每次构建只更新所选目标。检查终端最后的「已生成」路径与文件时间，避免误用上一次的文件。中间产物在 `.build/<目标>/`，不要单独把 `app.bin` 当成完整镜像。

```powershell
Get-ChildItem .\output\*_full.bin | Select-Object Name,Length,LastWriteTime
Get-FileHash .\output\*_full.bin -Algorithm SHA256
```

## 将镜像写入开发板

**先确认型号并备份原有数据。** 本工程适用于 AC7922AF、6.2 英寸 AXS15260D 屏和 16 MiB SPI NOR Flash。16 MiB 是芯片容量，打包后的镜像长度可能小于这个值。

- **用 Windows 下载**　使用支持 WL83 完整镜像写入的杰理下载工具，按工具对应版本的说明选择 SPI NOR 和正确的镜像。手动进入下载模式时，断电后按住板载 BOOT/UPDATE 键接入数据线，确认枚举为 `WL83UBOOT1.00`。下载工具若要求分段文件或专用升级包，请先核对模式，勿直接替换成 `*_full.bin`。
- **交给 Mac 烧录**　将所选 `*_full.bin` 复制到 Mac 上同一版本工程的 `output/` 目录。可用 `shasum -a 256 output/*_full.bin` 对照 Windows 上的 SHA-256，再按 [macOS 指南](macos-build-and-deploy.md) 操作。

本仓库的 [build.py](../build.py) 调用 `isd_download.exe` 时使用 `-package-only`，不会自动切换 CH32 或写入设备。完成下载后复位并参照 [首页的上电检查](../README.md) 验证实物。

## 常见问题

| 现象 | 处理方法 |
| --- | --- |
| `SDK manifest does not match` | 检查下方清单的换行和哈希。先保留本地修改，再用上面的克隆命令在新目录获取干净副本 |
| 提示 `modified`、`missing` 或 `extra` | 按报错定位 `sdk/` 下发生变化、缺失或多出的文件。不要通过重新生成清单跳过校验 |
| 找不到 `clang.exe` | 检查 `tools/pi32/bin/clang.exe` 是否存在，核对下载是否完整 |
| 路径报错或链接失败 | 缩短工程路径，避开空格。内存紧张时试用 `python build.py -j 4` |
| 打包出现 `Device Offline` | 离线打包无需连接设备。继续核对退出状态、「已生成」路径和文件更新时间 |

### 核对 SDK 清单

```powershell
git ls-files --eol firmware/sdk_v3.2.0.sha256
Get-FileHash firmware/sdk_v3.2.0.sha256 -Algorithm SHA256
```

Git 检出应显示 `i/lf` 和 `w/lf`。如果显示 `w/crlf`，说明工作区换行已转换。将哈希与 [sdk_integrity.py](../tools/sdk_integrity.py) 中的 `MANIFEST_DIGEST` 比较，忽略大小写。ZIP 解压目录没有 Git 索引，可直接检查哈希。
