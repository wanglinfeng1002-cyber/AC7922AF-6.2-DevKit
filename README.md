# 愤怒的小鸟 · AC7922AF

**简体中文** · [English](README.en.md)　 / 　[联系作者](#联系作者)　 / 　全部分支 · [Gitee](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [GitHub](https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit/tree/main)

**6.2″　·　1280 × 452　·　`game/angry-birds-widescreen-1280x452`**

向后拖动弹弓，调整角度后松手。左侧起点和右侧目标同时在画面中。

![愤怒的小鸟 屏幕预览](docs/images/angry-birds.webp)

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。

当前分支为 `game/angry-birds-widescreen-1280x452`，默认目标为 `angry_birds`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。需要原版 MiSans Medium 字体，可设置 `COVERDESK_MISANS_TTF` 指向本机 TTF 文件。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target angry_birds
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `angry_birds`。完整镜像为 `output/AC7922AF_DevKit_AngryBirds_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。旧参数 `--target pvz` 仍有效，中间目录沿用 `.build/pvz/`。需要生成网页升级包时，在构建命令后追加 `--web-package`，生成同名 `.fxu`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

[主界面](firmware/codex_pet/pvz/pvz_ui.c) 使用 1280×452 横屏。构建时将本分支素材准备到 `output/pvz_sd/pvz/`。核对 ab_bg.bin、ab_spr.bin、ab_bgm.bin 和字体，再将 `pvz/` 目录复制到 TF 卡根目录。保留已有存档。各分支沿用同一目录和 USB 协议，换分支后须核对素材名称。

USB 同步使用 `python tools/arcade/sync_arcade_sd.py --port <设备串口>`。请用当前设备的端口替换占位符。 Windows 端需要 pyserial。本地先用 `python tests/pvz_preview/test_sync.py` 检查素材和传输逻辑。

## 主机预览

在 Windows 的 PowerShell 中准备好 CMake、Ninja 和 MinGW GCC，先构建固件，再运行以下命令。

```powershell
cmake -S tests/pvz_preview -B .build/host -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cc
cmake --build .build/host --parallel 8
ctest --test-dir .build/host --output-on-failure
```

## 容器编译

调用 `tools/pvz/build_wl83_docker.sh` 前配置 `AC792_TOOLCHAIN_DIR`（含 pi32v2）和 `AC792_JLTOOLS_DIR`（含 isd_download、fw_add、ufw_maker）。默认使用本地 jieli-ac792:latest 镜像。Python 需为 3.10 或更高版本。

## 联系作者

**SILA**

[654955321@qq.com](mailto:654955321@qq.com) · [微信二维码](docs/images/sila-wechat.jpg) · [官网与下载](https://frenix.cn/products/chipmoe-62/plays/)

反馈问题时，请附上分支名、固件版本和复现步骤。

[<img src="docs/images/sila-wechat.jpg" width="180" alt="SILA 微信二维码">](docs/images/sila-wechat.jpg)
