# ✅ Codex Pet 提示音素材

源工程的 5 个 OGG/Opus 提示音已经用 ffmpeg 转码为 **MP3 (16kHz mono, VBR ~q4)**，体积非常小（每个 3-5KB），用杰理 SDK 自带 MP3 解码器即可直接播放。

## 📑 文件清单

| MP3 文件 | 体积 | 对应事件 (`codex_sound_id_t`) | 触发场景 |
|----------|------|------------------------------|----------|
| `popup.mp3` | 2.9KB | `CODEX_SOUND_CONNECT` / `CODEX_SOUND_MESSAGE` | USB 主机连接 / 收到 agent 回复 |
| `success.mp3` | 5.0KB | `CODEX_SOUND_SUCCESS` | 任务完成 (`task_complete`) |
| `exclamation.mp3` | 4.9KB | `CODEX_SOUND_ERROR` | 任务失败 (`failed`) / 协议不匹配 |
| `vibration.mp3` | 4.4KB | `CODEX_SOUND_WORKING` / `CODEX_SOUND_AVATAR` | 思考中 / 工具调用 / 切换形象 |
| `low_battery.mp3` | 5.1KB | `CODEX_SOUND_LOW_QUOTA` | Token 额度低于 20% |

## 📌 放置路径

根目录构建脚本自动把这 5 个 `.mp3` 文件纳入片内资源目录，无需拷贝到 SD 卡。运行时访问路径为 `mnt/sdfile/res/cfg/*.mp3`：

```
mnt/sdfile/res/
└── cfg/
    ├── popup.mp3
    ├── success.mp3
    ├── exclamation.mp3
    ├── vibration.mp3
    └── low_battery.mp3
```

## 🛠️ 集成状态

`codex_sound_jieli.c` 通过杰理 jlstream 的提示音播放器 `play_tone_file_callback("cfg/xxx.mp3", ...)`（`sdk/audio/interface/player/tone_player.c`，走 `stream.bin` 里的 "tone" 流程解码到 DAC）播放；文件名相对 `mnt/sdfile/res/`。播放任务保持四项队列、去重间隔与静音语义，结束/中止由播放器回调 `STREAM_EVENT_END`/`STREAM_EVENT_STOP` 通知。

本 SDK 没有 `audio_server` 服务，`stream.bin` 也没有 "music" 流程；此前 `server_open("audio_server", "dec")` 和 `music_file_play` 两种写法都不会出声，5.7 才改为 tone_player。
