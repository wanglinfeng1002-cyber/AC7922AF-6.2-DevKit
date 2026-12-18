import hashlib
from pathlib import Path
import tempfile
import unittest

from tools.sdk_integrity import verify


class SdkIntegrityTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.sdk = root / "sdk"
        self.sdk.mkdir()
        self.file = self.sdk / "board.c"
        self.file.write_bytes(b"one\ntwo\n")
        self.manifest = root / "sdk.sha256"
        content = (hashlib.sha256(self.file.read_bytes()).hexdigest() + "  board.c\n").encode()
        self.manifest.write_bytes(content)
        self.digest = hashlib.sha256(content).hexdigest()

    def verify(self):
        return verify(self.sdk, self.manifest, self.digest)

    def test_baseline(self):
        self.assertEqual(self.verify(), 1)

    def test_missing(self):
        self.file.unlink()
        with self.assertRaisesRegex(RuntimeError, "missing board.c"):
            self.verify()

    def test_extra(self):
        (self.sdk / "new.bin").touch()
        with self.assertRaisesRegex(RuntimeError, "extra new.bin"):
            self.verify()

    def test_crlf_is_modification(self):
        self.file.write_bytes(b"one\r\ntwo\r\n")
        with self.assertRaisesRegex(RuntimeError, "modified board.c"):
            self.verify()

    def test_manifest_replacement(self):
        self.manifest.write_bytes(b"")
        with self.assertRaisesRegex(RuntimeError, "pinned"):
            self.verify()

    def test_links(self):
        target = self.file.with_suffix(".bak")
        self.file.replace(target)
        try:
            self.file.symlink_to(target)
        except OSError as exc:
            self.skipTest(f"filesystem does not permit creating a symlink: {exc}")
        with self.assertRaisesRegex(RuntimeError, "link board.c"):
            self.verify()

    def test_parallel_batch_verification_and_tamper_detection(self):
        lines = []
        sub = self.sdk / "drivers"
        sub.mkdir()
        self.file.unlink()
        for idx in range(130):
            f = sub / f"mod_{idx:03d}.c"
            payload = f"/* module {idx} */\n".encode()
            f.write_bytes(payload)
            lines.append(f"{hashlib.sha256(payload).hexdigest()}  drivers/{f.name}\n")
        content = "".join(lines).encode()
        self.manifest.write_bytes(content)
        self.digest = hashlib.sha256(content).hexdigest()
        self.assertEqual(self.verify(), 130)

        (sub / "mod_099.c").write_bytes(b"/* tampered */\n")
        with self.assertRaisesRegex(RuntimeError, "modified drivers/mod_099.c"):
            self.verify()
