# AC7922AF 6.2 英寸 · 全景天气时钟 · 赛博珠峰

> **源码公开，仅限非商业使用。** 欢迎学习、DIY、修改和免费分享。未经权利人另行书面授权，禁止商用，包括销售预装设备、集成到商业产品或提供收费服务。第三方内容按各自条款使用。详见[许可全文](LICENSE)。
>
> **Source available for noncommercial use only.** Commercial use requires separate written permission. See the [license](LICENSE).

[官网整合驱动包](https://frenix.cn/products/chipmoe-62/plays/#drivers) · 按系统下载一次，切换玩法无需重新安装。烧录工具只负责固件与资源，不安装电脑端助手。

天气与校时地址默认留空。自行部署时在 firmware/codex_pet/everest/network_config.h 填写自有服务配置。未配置时不发起相关请求。

当前分支为 `display/scenic-weather-clock-everest`，默认目标为 `everest`。对应 1280×452 横屏，沿用 WL83 SDK 3.1.9。[全部分支与 SDK](https://gitee.com/Ergou-/AC7922AF-6.2-DevKit/tree/main) · [变更记录](CHANGELOG.md)

## Windows 构建

使用 Git、Python 3.10 或更高版本及随仓库提供的 PI32 工具链。在本分支根目录执行以下命令。

```powershell
python -X utf8 build.py --check-sdk
python -X utf8 build.py --target everest
python -X utf8 -m unittest discover -s tests -p "test*.py"
```

省略 `--target` 也会构建 `everest`。完整镜像为 `output/AC7922AF_DevKit_Everest_full.bin`，烧录地址 `0x000000`。默认只编译。最小彩条与触摸测试另用 `--target test`。

写入前备份，核对配对身份、同一 USB Hub 和唯一下载口。重启后按本次版本、首帧和至少 30 秒的运行日志验收。

## 使用与验证

[渲染引擎](firmware/codex_pet/everest/everest_engine.c) 使用 V5 三边景深和越框云层。检查 MSA321 倾角、触摸朝向、首次送屏以及联网后的时间和天气。配网代码复用 `everest/setup_wifi.c`。

在已安装 GCC 的环境运行下列回归。两条路径各渲染 360 帧，第二条模拟延迟完成的 DMA2D 复制。保留断言以检查缓冲区访问顺序。

```powershell
$src = "firmware/codex_pet/everest"
New-Item -ItemType Directory -Force .build | Out-Null
gcc -O3 -I$src tests/everest_preview/tilt_test.c "$src/everest_engine.c" -lm -o .build/tilt.exe
.build/tilt.exe
gcc -O3 -I$src tests/everest_preview/pixel_test.c "$src/everest_engine.c" -lm -o .build/cpu.exe
.build/cpu.exe
gcc -O3 -DCONFIG_EVEREST -I$src tests/everest_preview/pixel_test.c "$src/everest_engine.c" -lm -o .build/dma.exe
.build/dma.exe
```
