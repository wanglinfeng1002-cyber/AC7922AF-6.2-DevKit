import hashlib
import json
import tempfile
import unittest
from pathlib import Path

import build
import web_package as web


class AquariumWeb(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.source = root / "aquarium"
        self.source.mkdir()
        self.output = root / "public"
        self.package = root / "aq.fxu"
        for _, name in build.AQUARIUM_SD_ASSET_MAP:
            (self.source / name).write_bytes(b"art-" + name.encode())
        (self.source / "misans.ttf").write_bytes(b"ttf-data")
        (self.source / "private.log").write_bytes(b"private")
        payload = b"f" * 512
        meta = dict(format="FRENIX-USB-1", board=web.BOARD,
                    build=web.PREFIX.decode() + "a"*20 + "|",
                    size=len(payload), sha256=hashlib.sha256(payload).hexdigest())
        self.package.write_bytes(json.dumps(meta).encode() + b"\n" + payload)

    def stage(self):
        return web.stage_aquarium(self.package, self.source, self.output)

    def test_pinned_inventory(self):
        dest = self.stage()
        self.assertEqual(dest, self.stage())
        raw = (dest / "manifest.json").read_bytes()
        self.assertEqual(hashlib.sha256(raw).hexdigest(), dest.name)
        self.assertEqual(len(json.loads(raw)["assets"]), 30)
        self.assertFalse((dest / "private.log").exists())
        (dest / "misans.ttf").write_bytes(b"damaged")
        with self.assertRaises(ValueError):
            self.stage()

    def test_reject_damage_and_symlinks(self):
        f = self.source / "dance.bin"
        f.unlink()
        try:
            f.symlink_to(self.source / "private.log")
        except OSError as exc:
            if getattr(exc, "winerror", None) != 1314:
                raise
            # Windows 未启用符号链接权限时仍覆盖同一路径的拒绝分支。
            from unittest.mock import patch
            f.write_bytes(b"dance")
            original = Path.is_symlink
            with patch.object(Path, "is_symlink", lambda p: p == f or original(p)):
                with self.assertRaises(ValueError):
                    self.stage()
        else:
            with self.assertRaises(ValueError):
                self.stage()
        f.unlink()
        f.write_bytes(b"dance")
        self.package.write_bytes(self.package.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            self.stage()
        self.assertFalse(list(self.output.iterdir()))

    def test_windows_cdc(self):
        from unittest.mock import Mock, patch
        from tools.sync_aquarium_sd import WindowsCdc, SD_ASSET_ORDER
        self.assertEqual(set(SD_ASSET_ORDER), {n for _, n in build.AQUARIUM_SD_ASSET_MAP} | {"misans.ttf"})
        module = Mock()
        with patch.dict("sys.modules", {"serial": module}):
            port = WindowsCdc("COM_TEST")
            module.Serial.assert_called_once_with("COM_TEST", 115200, timeout=15, write_timeout=15)
            port.stream.read_until.return_value = b"AQPONG sd=1\r\n"
            self.assertEqual(port.readline(), "AQPONG sd=1")
            port.stream.write.return_value = 1
            with self.assertRaises(TimeoutError):
                port.write_all(b"AQPING\n")
            port.close()
            port.stream.close.assert_called_once()
