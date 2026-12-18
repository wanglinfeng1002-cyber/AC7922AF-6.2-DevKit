[简体中文](README.md) | **English**

# AC7922AF 6.2-inch DevKit · Codex Pet USB Terminal (`codex-pet`)

This branch ports the **Codex Pet USB Terminal** firmware to the AC7922AF 6.2-inch touch screen (`1280×452`), displaying live desktop AI session messages, account quota, and animated pet avatars over USB.

## Features

- **Power Management**: Configures `SGM41542S` on boot via `iic3` (`PB14/PB15`) with `PFM_DIS=1`, `SYS_MIN=3700 mV`, and `VINDPM=4100 mV`.
- **Display & Backlight**: AXS15260D 4-lane MIPI-DSI (`452×1280` native, rotated to `1280×452` landscape in LVGL, `COLMOD 0x3A=0x77`), SY7200 backlight on `PB1` soft-started at 1 kHz PWM to 45%.
- **Touch & Audio**: AXS15260 touch (`iic2` `PA14/PA15`, INT `PA13`, RST `PB0`); NS4150B amplifier mute control on `PC6`.
- **USB Composite Device**: CDC + read-only MSC (`VID:PID = 303A:4001`) supporting `codex_link v5`, 8 built-in pet animations, and Flash `PETA` A/B dynamic avatar slots.
- **Serial Logs**: `PB6` at `115200 8N1` via onboard CH32 bridge.

## Pinout

| Pin | Function |
| --- | --- |
| `PA12`, `PB1` | LCD reset (active low), SY7200 backlight (1 kHz PWM, active high) |
| `PA13` | AXS15260 touch interrupt (falling edge) |
| `PA14`, `PA15` | Touch SDA / SCL (`iic2`, 7-bit `0x3B`) |
| `PB0` | Touch reset (active low) |
| `PB6` | Serial log TX (`115200 8N1`) to onboard CH32 PB11 |
| `PB14`, `PB15` | SGM41542S PMU SCL / SDA (`iic3`, `0x6B`) |
| `PC6` | NS4150B amp enable (active low mute) |
| `PD8` | WS2812 `RGB_DIN` (MCLR reset disabled) |
| DSI D0–D4 | FPC2 MIPI-DSI data & clock lanes |

## Quick Start

```sh
# GitHub
git -c core.autocrlf=false clone -b codex-pet --single-branch https://github.com/wanglinfeng1002-cyber/AC7922AF-6.2-DevKit.git
cd AC7922AF-6.2-DevKit

# Gitee Mirror
# git -c core.autocrlf=false clone -b codex-pet --single-branch https://gitee.com/Ergou-/AC7922AF-6.2-DevKit.git
```

On Windows, run `build.bat` or `python build.py` to build `output/AC7922AF_DevKit_CodexPet_full.bin`, or `python build.py --target test` for the minimal color-bar & touch test image.

## Contact

For board adaptation and usage questions, contact **SILA**: [wanglinfeng1002@gmail.com](mailto:wanglinfeng1002@gmail.com).
