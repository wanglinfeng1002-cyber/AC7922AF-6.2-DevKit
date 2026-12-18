"""Protocol regression tests. No serial device is opened."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.pvz import sync_pvz_sd as sync

READY = "PVZPONG sd=1 bg=1 art=1"
LOADED = "PVZRELOADED ok=1 bg=1 art=1"


class FakeCdc:
    def __init__(self, *responses):
        self.responses = iter(responses)
        self.writes = []

    def write_all(self, data, **kwargs):
        self.writes.append(data)

    def readline(self, **kwargs):
        return next(self.responses)


class SyncTest(unittest.TestCase):
    def test_no_card_or_wrong_device(self):
        for ping in ("PVZERR cmd", "PVZPONG sd=0 bg=1 art=1"):
            cdc = FakeCdc(ping)
            with self.assertRaises(RuntimeError):
                sync.sync_assets(cdc, {"fn_bg.bin": b"abcd"}, True)
            self.assertEqual(cdc.writes, [b"PVZPING\n"])

    def test_failures(self):
        valid = [READY, "PVZREADY 2", "PVZACK 2", "PVZDONE fn_bg.bin 4", LOADED, READY]
        for i, fault in enumerate(["PVZERR", "PVZREADY 0", "PVZACK 3", "PVZDONE sprites.bin 4",
                                   "PVZRELOADED ok=0 bg=1 art=0", "PVZPONG sd=1 bg=0 art=1"]):
            with self.subTest(fault=fault), self.assertRaises(RuntimeError):
                sync.sync_assets(FakeCdc(*valid[:i], fault), {"fn_bg.bin": b"abcd"}, True)
        cdc = FakeCdc(*valid)
        sync.sync_assets(cdc, {"fn_bg.bin": b"abcd"}, True)
        self.assertEqual(cdc.writes[2:], [b"ab", b"cd", b"PVZRELOAD\n", b"PVZPING\n"])

    def test_recover_missing_in_memory_assets(self):
        data = b"abcd"
        stat = f"PVZSTAT fn_bg.bin 4 {hashlib.sha256(data).hexdigest()}"
        cdc = FakeCdc("PVZPONG sd=1 bg=1 art=0", stat, LOADED, READY)
        sync.sync_assets(cdc, {"fn_bg.bin": data}, False)
        self.assertEqual(cdc.writes[2], b"PVZRELOAD\n")

    def test_preflight(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(FileNotFoundError):
                sync.load_assets(Path(directory))
        with patch.object(sync.glob, "glob", return_value=["port1", "port2"]):
            with self.assertRaises(RuntimeError):
                sync.find_cdc_port()


if __name__ == "__main__":
    unittest.main()
