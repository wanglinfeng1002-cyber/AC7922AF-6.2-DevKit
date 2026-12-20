# 3D 鱼缸 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`interactive/cyber-aquarium-3d-dual-tank`**

单屏可以投喂，双屏可以联动。图中是七组场景之一，鱼群在荷叶下游动。

![3D 鱼缸 屏幕预览](docs/images/cyber.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。

当前分支为 `interactive/cyber-aquarium-3d-dual-tank`，默认目标为 `aquarium`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。需要原版 MiSans Medium 字体，可设置 `COVERDESK_MISANS_TTF` 指向本机 TTF 文件。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target aquarium
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `aquarium`。完整镜像为 `output/AC7922AF_DevKit_Aquarium_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。需要生成网页升级包时，在构建命令后追加 `--web-package`，生成同名 `.fxu`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

[水族缸源码](firmware/codex_pet/aquarium/) 使用七组 3D 场景。`aquarium_ui.c` 组合存档、运动预测和手势模块。构建后将 `output/aquarium_sd/aquarium/` 复制到 TF 卡根目录，合计 30 个文件，包含完整 MiSans。也可运行 `python tools/sync_aquarium_sd.py --port <设备串口>`。Windows 需要 pyserial。

双屏使用同一份完整镜像，分别核对左右角色、TF 加载、首帧、双机联动及断连恢复。网页素材清单位于 `output/aquarium-web/<摘要>/manifest.json`。

## 主机预览

在 Windows 的 PowerShell 中准备好 CMake、Ninja 和 MinGW GCC，先构建固件，再运行以下命令。

```powershell
cmake -S tests/aquarium_preview -B .build/host -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cc
cmake --build .build/host --parallel 8
ctest --test-dir .build/host --output-on-failure
$env:AQUARIUM_TEST_SD_DIR = (Resolve-Path output/aquarium_sd).Path
$env:COVERDESK_SD_DIR = $env:AQUARIUM_TEST_SD_DIR
$env:COVERDESK_ASSET_DIR = (Resolve-Path .build/aquarium/pack/cfg).Path
$env:AQUARIUM_CHECK_MOTION = "1"
Push-Location .build/host
try { .\aquarium_preview.exe } finally { Pop-Location }
```

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
