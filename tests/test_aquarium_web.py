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
        f.symlink_to(self.source / "private.log")
        with self.assertRaises(ValueError):
            self.stage()
        f.unlink()
        f.write_bytes(b"dance")
        self.package.write_bytes(self.package.read_bytes()[:-1])
        with self.assertRaises(ValueError):
            self.stage()
        self.assertFalse(list(self.output.iterdir()))
