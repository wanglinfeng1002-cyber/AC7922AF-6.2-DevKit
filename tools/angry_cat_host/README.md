# 黑猫工位 · USB 同步助手（Windows）

无边框圆角 USB 弹窗伴侣，风格与 Cover Desk Windows 设备助手一致。角色切换（5 角色）、键盘配色（3 套紧凑配列）和触摸互动均在 6.2 寸副屏上直接完成，上位机不提供配置菜单，仅负责：

- 自动发现并连接黑猫工位 USB CDC 串口（`VID_303A&PID_4001`，`CAT 4` 协议）
- 自动校时（每 30 秒同步一次）
- 在开启同步后，通过 Win32 Raw Input 转发物理键位与鼠标动作（不转换、不记录文本）
- 单实例运行：再次打开自动唤起状态弹窗；关闭按钮自动收进系统托盘；支持 `--sync` 参数随 Windows 登录静默启动到托盘

## 编译与运行
```powershell
dotnet build tools/angry_cat_host/AngryCatHost.csproj -c Release
.\tools\angry_cat_host\bin\Release\net8.0-windows\AngryCatHost.exe
```
