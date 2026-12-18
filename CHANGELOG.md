# 变更记录

## 2026-12-18 — 黑猫工位 desk-v8 隐藏怒气条并加快消气

- 五个角色通过表情、动作和爆发效果表现怒气。停手 2.5 秒后每 130 毫秒减少 1 点，保留原有连击加成和五档阈值。
- 69 张同一动画时刻的 LVGL 回放与 desk-v7 对照，怒气条区域外像素一致。591C 已写入完整镜像 9fcb045d0634，首帧 1.185 秒，持续观察 30 秒。USB 回放 36 次按键后依次读到五档，约 15.52 秒归零。熊猫待机、满怒、归零时原进度条区域均与 LVGL 背景相同。

## 2026-12-18 — 黑猫工位 desk-v7 键盘与桌沿对齐

- 三款键盘统一为 670×152，左上角 (490, 300)。键盘底边贴齐屏幕，右侧留 120 像素。五个角色的原画位置不变，桌沿统一到 y=300，鼠标和双爪随键盘调整。
- 同源 LVGL 复测 15 种搭配、25 种表情、左右切换、87 个扫描码、可见键落点和高亮。Windows 预览窗口回放通过。
- 591C 已写入完整镜像 71a3d2e37a20，首帧 1.185 秒。三款配色各回读一帧，键盘 x=490～1159、y=315～451 区域与模拟逐像素一致。抹茶熊猫待机约 29.2 帧/秒，月夜耳机兔每 95 毫秒一次按键的 USB 回放约 20.1 帧/秒，重复按下去重后收到 87 次，全部释放。

## 2026-12-18 — 极简 USB 弹窗上位机 4.1 与固件代码安全优化

- **USB 弹窗上位机（无配置菜单）**：将 `tools/angry_cat_host/` 重构为与 Cover Desk 设备助手一致的无边框圆角插画 USB 弹窗卡片（`780×442`），移除角色/配色/亮度/演示等冗余配置菜单（均在副屏本地操作），仅保留 USB 连接状态卡、实时手速/计数、Windows 开机自启、`开启/暂停键鼠同步` 与 `释放串口/重新连接`；新增单实例互斥与再次启动唤醒弹窗、`--sync` 托盘静默运行，并通过 `EnsureHandle()` 修复串口握手快于 `SourceInitialized` 导致误报监听注册失败的竞态。
- **固件端安全与健壮性优化**：`angry_cat_app.c` 修正 `save_choice()` 日志输出目标角色并增加 VM 写失败指数退避（最高 30 s），`on_frame()` 改为追踪显式 `pending_submitted` 指针；`angry_cat_effects.h` 为 `popup_key()` 补充像素边界裁切与空尺寸保护、为 `paint_head()` 增加 `dx/dy` 显式钳位；`angry_cat_scene.h` 的 `stroke()` 粗笔划优化改为命名常量边界检查。
- **仓库清理**：移除切到 `desk.bin` / `desk_data.c` 流水线后不再引用的旧版 `tools/pack_angry_cat_art.py`、`angry_cat_art.{h,c}` 与旧背景源图。
- **涉及**：`firmware/codex_pet/components/codex_pet/src/{angry_cat_app.c,angry_cat_effects.h,angry_cat_scene.h}`、`tools/angry_cat_host/{AngryCatHost.csproj,App.xaml,App.xaml.cs,MainWindow.xaml,MainWindow.xaml.cs,CardArt.png,README.md}` 及本记录。
- **验证**：`build.py --check-sdk`（SDK `39b494862` 10,622 文件）通过；`tests` 回归 19 项通过（1 项跳过）；`dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release` 0 警告 0 错误通过；`python -X utf8 build.py --target angry_cat` 生成 `AC7922AF_DevKit_AngryCat_full.bin`（11,636,736 B，SHA-256 `7beccaed7a8e55c328590523a5e0710ac836a5ca118d62f1ac12a0acfc8e7057`）并烧录至 `AF-5323`（`50031779089B591C`），冷启 1.185 s 首帧、直出 `84/85`、触摸与零异常均通过，新版 USB 弹窗上位机启动后成功独占连接并自动校时。

## 2026-12-18 — 黑猫工位五级怒气与居中键帽

- 五个角色随连续敲击逐级变脸。怒气达到 100 时爆发一次，停手约 3 秒后逐步消气。长按同一个键只计一次，鼠标操作不增加怒气。
- 新按键在屏幕中央弹起、回弹并淡出，连打时旧键帽向两侧散开。保留三套紧凑配列和全部 87 个输入键。
- 继续使用 CAT 4 和上位机 4.0。新增只读查询 `CAT RAGE?`，返回怒气值、表情级别和爆发状态。清零计数会清空怒气，切换角色或键盘保留怒气。

## 2026-12-17 — 黑猫工位五角色与 Windows 上位机 4.0

- 保留黑猫，增加温泉水豚、抹茶熊猫、快递柴柴和月夜耳机兔。点角色面部循环切换，点左侧色卡换键盘。角色和键盘独立保存，停止切换约一秒后写入设备。
- 87 键联动沿用紧凑配列，切换时保留键鼠状态和计数。水豚的橘子、熊猫的睡眠、柴犬的尾巴和兔子的耳机随操作变化。
- CAT 4 配套上位机 4.0。CAT ROLE 0～4 选择角色，CAT THEME 0～2 选择键盘。CAT PING 末两项依次为键盘编号和角色编号。

## 2026-12-17 — 黑猫工位紧凑键盘

- 蓝红银、蓝白金用五排 68 键，独角兽白红用六排 83 键。方向键紧靠右 Shift，导航键沿外侧单列排列。
- 保留 CAT 3 和全部 87 个输入键。没有独立键帽的按键只显示键名浮标并计数，切换主题按新布局更新落爪与高亮，保持按住状态。

## 2026-12-17 — 黑猫工位 87 键三主题与 Windows 上位机 3.0

- 仅保留蓝红银、蓝白金、独角兽白红。移除数字区及旧配列切换命令。切换主题不释放正在按住的键，也不改变当前计数。
- 设备上点按时钟下的色卡，Windows 端可直接选配色。协议版本为 CAT 3，CAT THEME 0～2 选择主题，CAT PING 最后一个字段返回板端配色编号。
- 独立预览、板端和上位机使用相同的 87 键范围。LVGL 回放逐主题测试 87 键和数字区过滤，使用同一套按下、释放和悬浮提示。

## 2026-12-17 — 黑猫工位实机版与 Windows 上位机 2.0

- angry_cat 使用确认版的 104 和 87 键布局。键帽朝向猫，气泡朝向用户。两只爪响应组合键和鼠标拖动。屏幕与上位机均可切换配列。
- Windows 上位机用 CAT 2 自动握手、自动校时。仅开启同步后转发按下、松开及鼠标位置和按键状态。显示具体键名，输入敏感内容前可暂停同步。
- LVGL RGB565 逐键测试和 591C USB 回放通过，实机首帧 1.165 秒。上位机版与独立预览的说明分别见 tools/angry_cat_host 和 tests/angry_cat_preview。

## 2026-12-17 — `angry-cat-desk`：Nano Banana 手绘插画风 UI 升级 + WL83 JLVG DDR 异常与上位机键鼠无响应修复

- **Nano Banana 手绘插画 UI 与 6 帧序列动画**：使用 Nano Banana 生成奶油手账风 `1280×452` 工位底图与 6 帧一致的暴躁黑猫敲键盘序列图（发呆、左爪拍键、右爪拍键、双爪+甩尾狂拍、高速甩尾蓄力、侧瞪点鼠标），新增 `tools/pack_angry_cat_art.py` 对齐键盘底边并预合成到木桌背景，生成 `angry_cat_art.c/.h`（RGB565，3,737.2 KiB）。
- **修复 WL83 JLVG 读取 Flash 贴图触发 `CPU1 exception_analyze (EMU_MSG = 0x4)`**：`lv_draw_jlvg_img.c` 会对图像源执行 `DcuFlushRegion()` 并交由硬件 JLVG DMA 读取，直接传 XIP Flash `const` 指针会引发异常；在 `angry_cat_app.c` 改为分配 32 字节对齐 DDR 缓冲（底图 1.10 MiB + 单帧活跃猫图 434 KiB），切帧时 `memcpy` + `DcuFlushRegion` + `lv_obj_invalidate`。
- **修复 Windows 上位机按键无响应**：`Win32Serial.cs` 在 `EscapeCommFunction(SETDTR)` 后增加 `180 ms` 等待与缓冲清空，避免 WL83 `cdc_endpoint_init()` 吞掉首个 `CAT?` 握手包（并在 `CatLinkService.cs` 增加一次重试）；将 `GlobalInputHook.cs` 从 `WH_KEYBOARD_LL` 升级为 Win32 Raw Input（`RIDEV_INPUTSINK`），确保后台/切窗下全局键鼠动作稳定捕获且零延迟。
- **涉及**：`tools/pack_angry_cat_art.py`、`firmware/codex_pet/assets/angry_cat/`、`firmware/codex_pet/components/codex_pet/include/angry_cat_art.h`、`firmware/codex_pet/components/codex_pet/src/generated/angry_cat_art.c`、`firmware/codex_pet/components/codex_pet/src/angry_cat_app.c`、`firmware/codex_pet/board/wl83/Makefile`、`tools/angry_cat_host/{Win32Serial.cs,CatLinkService.cs,GlobalInputHook.cs,MainWindow.xaml.cs}` 及本记录。
- **验证**：
  - `build.py --check-sdk`（SDK `39b494862` 10,622 文件）通过；`dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release` 0 警告通过；`python -X utf8 build.py --target angry_cat` 生成 `output/AC7922AF_DevKit_AngryCat_full.bin`（6,766,592 B，SHA-256 `ec90dfd942d004d92e38838c71f4b13b031363a631ca270c47174c7171564f43`）。
  - 实机烧录（`AF-5323ABCDBD0ABE1AFFFFFFFF` ↔ `50031779089B591C`）：冷启 1.17 秒输出 `[AngryCat] ready 1280x452 bsp-banana` 与 `[AngryCat] first frame submitted`，1.23 秒 USB CDC 上线，1.90 秒触摸在线，8 秒稳态与 6 帧高速连打/真机触屏戳猫全程零异常；启动 `AngryCatHost.exe` 后实测验证 `COM425` 返回 `ERROR_ACCESS_DENIED (5)` 确认已被上位机成功握手并独占连接。

## 2026-12-17 — `angry-cat-desk`：基于轻量 `codex/bsp` 实现「暴躁猫猫」副屏动画固件与 Windows 上位机

- **轻量 BSP 独立目标 `angry_cat`**：从 `codex/bsp`（WL83 SDK V3.2.0 `39b494862`）新建分支 `angry-cat-desk`，新增默认目标 `angry_cat`（输出 `output/AC7922AF_DevKit_AngryCat_full.bin`，保留 `hw_test` 与 `test`）；跳过冷启 3 秒 SD 等待与 BLE 初始化，上电约 1.18 秒直入 `1280×452` 全屏动画。
- **副屏动画与直连 USB CDC 协议**：新增 `angry_cat_app.c/.h`，基于 LVGL 矢量图元绘制暴躁敲键盘小黑猫（飞机耳、斜眼 V 眉、红温张嘴露虎牙、红蓝怒气符、30 键位 3D 白色迷你机械键盘、左右独立猫爪、高速/空格回车触发尾巴卷起抽键盘、火花与 `LMB`/`RMB`/`MID` 鼠标点击气泡），内置工位白/夜班黑主题、点屏戳猫、统计清零和背光亮度调节；通过 HUSB（`usb_id = 1`）5 ms 轮询支持 `CAT?`、`CAT PING`、`CAT THEME <0|1>`、`CAT BRIGHT <10..100>`、`CAT RESET` 与无应答低延迟 `CAT K` / `CAT M` 事件帧。
- **Windows 端上位机**：新增 `tools/angry_cat_host/`（.NET 8 WPF + 系统托盘），电脑端不弹任何桌宠窗口；通过 Win32 全局低级键鼠钩子仅同步左右手/尾击方向与虚拟键位编号（不记录或传输具体字符），支持自动发现 `VID_303A&PID_4001` 串口、远程主题/亮度切换、模拟暴躁连打与托盘后台运行。
- **涉及**：`build.py`、`firmware/codex_pet/app_lvgl_page.c`、`firmware/codex_pet/app_main.c`、`firmware/codex_pet/board/wl83/Makefile`、`firmware/codex_pet/components/codex_pet/include/angry_cat_app.h`、`firmware/codex_pet/components/codex_pet/src/angry_cat_app.c`、`tools/angry_cat_host/` 及本记录。
- **验证**：
  - `python -X utf8 build.py --check-sdk`：通过（SDK `39b494862` 10,622 文件校验通过）。
  - `python -X utf8 -m unittest discover -s tests -v`：通过（19 项运行通过，1 项跳过）。
  - `dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release`：通过（0 错误 0 警告）。
  - `python -X utf8 build.py --target angry_cat`：通过，生成 `output/AC7922AF_DevKit_AngryCat_full.bin`（2,945,024 B，SHA-256 `ccc1c360944e8635118cbce8f2c58ff1fd915cdc65a6e46bc88f685918b2ed87`）。
  - 实机烧录与联调（CH32 `AF-5323ABCDBD0ABE1AFFFFFFFF` ↔ 设备 `50031779089B591C`，端口 `COM425`）：配对 Hub 核对与 Flash UUID 写入通过；冷重启 1.18 秒输出 `[AngryCat] ready 1280x452 bsp-lite` 与 `[AngryCat] first frame submitted`，1.23 秒 USB CDC 上线，1.91 秒 AXS15260 触摸在线，全程零异常；`COM425` 实测 `CAT? -> CAT 1`、`CAT PING`、`CAT BRIGHT 80/100`、`CAT THEME 1/0`、`CAT RESET` 及 19 条键鼠连打/鼠标气泡事件全部通过，CH32 调试串口无报错，并已启动 `AngryCatHost.exe` 联机运行。

## 2026-12-10 — 清理为纯正 BSP 仓库并升级至官方 WL83 SDK V3.2.0

- **官方 SDK 升级至 V3.2.0**：将 `sdk/` 整体升级为杰理官方 `AC792N_SDK_BETA_V3.2.0_2026_12_01`（commit `39b494862`），生成 `firmware/sdk_v3.2.0.sha256` 清单（10,622 个文件）并同步更新 `tools/sdk_integrity.py` 完整性校验。
- **剥离业务底包与无关面板代码**：移除上层业务 UI、资产、虚拟 U 盘、旧面板及无关脚本，仓库仅保留 `hw_test`（默认，输出 `AC7922AF_DevKit_HWTest_full.bin`）与 `test`（最小屏测，输出 `AC7922AF_DevKit_AXS15260D_v0.2_full.bin`）两个纯 BSP 目标，并将 USB 设备精简为 `CDC_CLASS | MIC_CLASS`。
- **文档与 macOS 工具链同步**：更新 `README.md`、`docs/macos-build-and-deploy.md`、`tools/macos/README.md` 与 `flash_devkit_mac.py` 帮助提示中的 SDK 版本及默认固件文件名。

## 2026-12-10 — `hw-test`：修复产测页陀螺仪无法持续采集与界面刷新的问题

- 修复互斥锁返回值误判导致的采集卡死：[codex_hw_test.c](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) 将 `hw_imu_timer_cb()` 中的 `os_mutex_accept(&s_imu_mutex) != 0` 改为 `os_mutex_pend(&s_imu_mutex, 2) != 0`，避免拿锁后未释放导致采集任务阻塞，并增加 50 ms（20 Hz）刷新节拍与确认日志。
- 修正 `MSA321` 上电唤醒顺序与持续保活：[codex_hw_test.c](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) 在 `hw_imu_configure()` 中改为先写 `0x11 = 0x1E` 退出挂起进入 Normal 模式，再写 `0x10 = 0x07`（125 Hz）和 `0x0F = 0x02`（±8g）并回读校验。

## 2026-12-10 — `hw-test`：硬件产测新增陀螺仪/加速度计检测与 TF 卡真扇区复检

- 新增 `iic3` 姿态传感器实时测试：[codex_hw_test.c](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) 轮询 `iic3`（PB14/PB15）识别板载 `MSA321`（`0x62`/`0x26`，屏蔽电源芯片 `0x6B` 写操作，兼容 `QMI8658`/`SC7A20`），并在第 3 张卡片显示实时倾角气泡图与三轴读数。
- 修复 TF 卡复检与静态扇区缓冲问题：[device_mount.c](firmware/port/system/device_mount.c) 新增 `codex_sd0_recheck()` 重挂与 0 扇区实读校验，并将 `sd_recheck_sector[512]` 设为 `__attribute__((aligned(32)))` 静态缓冲避免栈对齐越界。

## 2026-12-10 — `hw-test`：硬件产测页旋转 180° 与板载麦克风实时频谱

- 统一显示与触摸方向：[board_ac7923af.h](firmware/codex_pet/board/wl83/board_ac7923af.h) 启用 `TCFG_AXS15260D_REVERSE_LANDSCAPE=1`，统一 `1280×452` 横屏与触控镜像参数。
- 新增板载麦克风收音与实时频谱：[codex_hw_test.c](firmware/codex_pet/components/codex_pet/src/codex_hw_test.c) 注册 `codex_usb_mic_set_ambient_listener` 无锁双缓冲回调，配合 256 点 Q14 定点 Hann 窗 FFT 显示 24 段频谱、峰值帽与 VU 指示。
