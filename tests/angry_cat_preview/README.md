# 黑猫工位 LVGL 预览

## 桌沿、键盘及角色切换

在 1280×452 的画面上，键盘和桌面都从 y=300 延伸至 y=451。键盘左上角为 (490, 300)，大小为 670×152，右侧空出 120 像素。按键单位宽 41 像素，左右两侧各留 7 像素。配色、按下切片和触摸坐标由同一份键位表确定。修改布局后先运行下文的 bake，再构建 board_test。

左右滑动角色区域即可切换，轻扫不足 92 像素时回弹。点角色可前进一位。角色左右移动时，键鼠、桌面与时钟固定。运行 `.build/cat-live/board_test.exe --motion` 可导出 `.build/motion.raw`，为 540 帧 1280×452 RGB565LE 数据，按每秒 30 帧播放共 18 秒。板上实际送屏帧数见 CatPerf 日志。

## 设备同源的五级怒气回放

在仓库根目录运行以下命令。使用已生成的设备资源，输出到 `output/AngryCat-LVGL`。回放检查 5 个角色的 25 种表情、3 种键盘搭配、87 键、按住去重、消气和计时器回绕。

```powershell
cmake -S tests/angry_cat_preview -B .build/cat-live -G "MinGW Makefiles" -DCMAKE_MAKE_PROGRAM=mingw32-make
cmake --build .build/cat-live --target board_test -j8
New-Item -ItemType Directory -Force output/AngryCat-LVGL
.build/cat-live/board_test.exe
.build/cat-live/board_test.exe --demo
```

最后一条可选命令生成 `.build/rage-demo.raw`，格式为 1280×452 RGB565LE，20 帧/秒，共 40 秒，约 883 MiB。可用 FFmpeg 转换。

```powershell
ffmpeg -f rawvideo -pixel_format rgb565le -video_size 1280x452 -framerate 20 -i .build/rage-demo.raw -c:v libx264 -pix_fmt yuv420p output/AngryCat-LVGL/rage-demo.mp4
```

运行 `.build/cat-live/board_test.exe --cooldown` 可生成 `.build/cooldown.raw`，以每秒 30 帧播放共 22 秒。回放从熊猫待机开始，包含 34 次按键、满怒爆发和完整消气过程，自动检查满怒及归零时刻。

单次按键加 1 点，两键间隔不超过 240 ms 时加 2 点，不超过 120 ms 时加 3 点。每 20 点升一级，80 点进入第五级，首次到 100 点爆发 900 ms。怒气由角色表情和动作呈现，隐藏进度条。停手 2.5 秒后每 130 ms 减 1 点，满怒到归零共 15.5 秒。设备可用 `CAT RAGE?` 查询，`CAT CLEAR` 只释放按住状态，`CAT RESET` 同时清零统计和怒气。

## 原版 Windows 交互预览

这是 angry-cat-desk 的独立 Windows 预览，使用项目 SDK 的 LVGL 9.3.0 软件绘制，帧缓冲为 1280×452 RGB565。程序从 Windows 字体目录读取 Arial Black，插画已嵌入。程序不连接串口，不注册全局键盘钩子，不保存按键历史。默认手动模式使用电脑当前日期和时间，统计从零开始。

点击时钟下的三块色卡切换蓝红银、蓝白金和独角兽白红主题。点击咖啡杯播放或停止 16 秒演示，键盘或鼠标按键也会接管演示。演示输入计入窗口内统计，关掉窗口后清零。按键提示会在屏幕上短暂显示，请不要在预览窗口里输入密码。系统保留的快捷键可能被 Windows 拦截。

键盘按美国 ANSI 物理位置映射。猫在键盘对面，故键位和键面文字一同旋转 180°，按键气泡和统计文字则朝向用户。只接收 87 键输入，忽略数字区。两款蓝色键盘用五排 68 键，独角兽用六排 83 键。右 Alt 旁是实体 Menu，右 Win、Home、Scroll Lock、Pause 只弹出提示。五排中 F1～F12、Print Screen、Insert、反引号也只弹出提示。鼠标在窗口内移动时，猫的鼠标在桌上有限范围内移动。鼠标按住时一只爪负责拖动，另一只爪响应键盘。

## 复现

在本目录运行下列命令，使用带有 MinGW、CMake 及 windres 的 Windows 环境。导出脚本使用 Python 的 imageio_ffmpeg 模块。默认构建保留布局与字形断言。

```powershell
cmake -S . -B ../../.build/cat-live -G "MinGW Makefiles" -DCMAKE_MAKE_PROGRAM=mingw32-make
cmake --build ../../.build/cat-live -j8
python -X utf8 export.py
```

`--check` 通过本程序自己的窗口消息回放键盘、鼠标和主题切换。`--capture` 输出固定时钟及初始计数的演示帧。每次导出会产生约 530 MiB 的临时帧文件。视频按 30 帧每秒编码，不能据此推算板端帧率。

## 素材

内置 ImageGen 生成的确认稿为 reference.png，分层底图为 desk.png。提示词要点为奶油色纸面、橙色领巾、半闭黄眼黑猫、左侧咖啡杯和铅笔、浅木桌面。底图留出左右前爪、尾巴、键鼠、文字与反馈位置。动画与键帽由 LVGL 在运行时绘制。

## 开发板共用场景

五角色固件使用 board_test 验收。上面的独立手动预览保留黑猫原型。四张无键鼠底图在 roles 目录，按温泉水豚、抹茶熊猫、快递柴柴和月夜耳机兔顺序打包。运行时只替换角色背景或键盘层。点脸切换角色，色卡只换键盘。

在仓库根目录运行。首次使用先按上面的选项配置 .build/cat-live。只有变更确认图、键盘或文字蒙版时才需要重新运行 bake。保留生成的 desk.bin 和 generated/desk.h 配套更新。board_test 用与 WL83 相同的场景代码绘制，逐个角色和配色组合验证 87 个按键的按下、重复、释放和 17 个独立数字区键的过滤，复测按住按键换色，复查 LVGL 输出像素和跨年时钟。

```powershell
cmake --build .build/cat-live --target bake -j8
.build/cat-live/bake.exe
New-Item -ItemType Directory -Force output/AngryCat-LVGL
cmake --build .build/cat-live --target board_test -j8
.build/cat-live/board_test.exe
python -X utf8 build.py --target angry_cat
```

主机回归帧为 role角色号-配色号.raw 和 rest角色号-配色号.raw，尺寸为 1280×452，编码为 RGB565LE。板端通过 CAT 4 握手后校时。诊断时可用 CAT FRAME 0 暂存最近一次 LVGL 刷新完成时的场景帧并读取首八行，后续参数按 8 递增至 448。最后一块只有 4 行。每行 2560 字节。停止请求 1.5 秒后释放快照。回读期间不要同时运行上位机。回读结果只反映送入显示层的内容，面板方向和实际亮度另验。
