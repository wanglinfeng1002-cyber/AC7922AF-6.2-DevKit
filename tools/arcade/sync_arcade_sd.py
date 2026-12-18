"""独立游戏的 USB 同步入口，沿用原 PVZ CDC 协议。"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.pvz.sync_pvz_sd import load_assets as validate_arcade_assets, main

if __name__ == "__main__":
    main()
