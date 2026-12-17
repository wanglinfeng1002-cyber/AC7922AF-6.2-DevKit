# 变更记录

## 2026-12-17 — macOS Docker 编译与原生烧录

- `python3 build.py` 在 Mac 上自动准备 Linux/amd64 工具链，构建硬件测试页。加 `--target test` 可生成彩条触摸镜像。工具包固定版本并核验 SHA-256，构建阶段禁用容器网络且不挂载 USB。
- 新增 `--flash`，构建成功后检查 USB 服务版本、唯一目标板和下载口，再调用原生备份、写入及回读流程。默认只编译。
- [Mac 图文教程](docs/macos-build-and-deploy.md) 包含环境检查、两种目标、服务排错和实际启动验收步骤。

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
