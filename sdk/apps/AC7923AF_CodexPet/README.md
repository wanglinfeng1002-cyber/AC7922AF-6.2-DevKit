# 6.2 寸 AXS15260D 宠物应用

本目录是工程唯一应用。板级入口位于 `board/wl83`，默认 1280×452 横屏，LCD 输入 RGB565，面板输出 RGB888、4 Lane MIPI DSI。保留屏幕初始化命令和触摸引脚，DSI 消隐时序、LCD 双缓冲及方向封装对齐 6.2 寸参考工程，具体参数见根目录 README。

统一通过工程根目录的 `build.cmd` 或 `flash.cmd` 构建、烧录。编译器、SDK 库和资源均随工程提供。

- `components/axs15260d`：LCD 初始化序列与显示接口。
- `components/codex_pet`：宠物动画、中文界面、消息和额度卡、USB CDC JSONL、提示音。
- `assets/sounds`：打包进片内文件系统的提示音。
- `app_lvgl_page.c`：初始化 LVGL，使用固件内置中文位图字体，不等待 SD 字体。

烧录及测试方法、板级引脚和独立性边界见根目录 README。
