import os
from pathlib import Path
from tempfile import TemporaryDirectory
import threading
import time
import unittest
from unittest.mock import patch
import coverdesk as sdk

SERIAL = "0123456789ABCDEF"


class Tests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        env = patch.dict(os.environ, LOCALAPPDATA=folder.name)
        env.start()
        self.addCleanup(env.stop)

    def test_protocol(self):
        for p in sdk.PROVIDERS:
            for state in sdk.STATES:
                args = {"tokens": 7} if state == "usage" else {}
                m = sdk.message(p, state, **args)
                self.assertEqual((m["provider"], m["v"]), (p, 5))
                self.assertNotIn("text", m)
        self.assertEqual(sdk.message("gemini", "busy", "检查文档")["text"], "检查文档")

    def test_reject(self):
        for args in [("other", "start"), ("codex", "fw_begin"), ("gemini", "busy", "\n"),
                     ("codex", "busy", "字"*161), ("codebuddy", "done", "private"),
                     ("codex", "usage", "", True), ("codex", "usage", "", -1)]:
            with self.assertRaises(ValueError):
                sdk.message(*args)
        with self.assertRaises(ValueError):
            sdk.inbox("../invalid")

    def test_expired(self):
        with self.assertRaises(TimeoutError):
            sdk.send(SERIAL, "codex", "start", timeout=.06)
        self.assertEqual(list(sdk.inbox(SERIAL).iterdir()), [])


if __name__ == "__main__":
    unittest.main()
