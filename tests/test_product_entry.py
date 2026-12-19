"""检查真实参数解析和分支说明，测试期间不调用编译器或访问硬件。"""
import argparse
from pathlib import Path
import unittest
from unittest.mock import patch

import build


class ProductEntryTests(unittest.TestCase):
    def test_default_and_image(self):
        class Parsed(Exception):
            pass

        parse = argparse.ArgumentParser.parse_args
        def stop_at_parse(parser):
            args = parse(parser, [])
            self.assertEqual(args.target, "workspace")
            self.assertFalse(getattr(args, "flash", False))
            raise Parsed

        with patch.object(argparse.ArgumentParser, "parse_args", stop_at_parse):
            with self.assertRaises(Parsed):
                build.main()
        name = build.IMAGE_NAMES["workspace"]
        self.assertEqual(name, "AC7922AF_DevKit_AntigravityAssistant_full.bin")
        readme = (Path(__file__).resolve().parents[1] / "README.md").read_text(encoding="utf-8")
        self.assertIn(name, readme)
        self.assertIn("ai/antigravity-assistant", readme)

    def test_supported_targets(self):
        self.assertEqual(build.TARGET_ALIASES.get("workspace", "workspace"), "workspace")
        self.assertEqual(set(build.BUILD_TARGETS), set(build.IMAGE_NAMES) | set(build.TARGET_ALIASES))
        self.assertLessEqual(set(build.TARGET_ALIASES.values()), set(build.IMAGE_NAMES))
        self.assertIn("test", build.BUILD_TARGETS)

    def test_offline_input_matches_firmware(self):
        from tools.workspace_flasher.build_offline_package import DEFAULT_FXU
        self.assertEqual(DEFAULT_FXU.name, Path(build.IMAGE_NAMES["workspace"]).with_suffix(".fxu").name)

    def test_workspace_flasher_uses_serial_lease(self):
        root = Path(__file__).resolve().parents[1] / "tools" / "workspace_flasher"
        src = root / "src"
        self.assertTrue((src / "SerialLease.cs").is_file())
        self.assertTrue((src / "SerialLease.ps1").is_file())
        csproj = (src / "AIWorkspaceFlasher.csproj").read_text(encoding="utf-8")
        self.assertIn('Include="SerialLease.ps1" LogicalName="SerialLease.ps1"', csproj)
        main_cs = (src / "MainWindow.xaml.cs").read_text(encoding="utf-8")
        app_cs = (src / "App.xaml.cs").read_text(encoding="utf-8")
        self.assertIn("SerialLease.Acquire(", main_cs)
        self.assertIn("SerialLease.Acquire(", app_cs)
        self.assertNotIn("CloseMainWindow(", main_cs)
        self.assertNotIn("CoverDesk 桌面助手", main_cs)
        from tools.workspace_flasher.build_offline_package import make_readme
        readme = make_readme("1.0.0", "0123456789abcdef0123", 145, 100.0, "0" * 64)
        self.assertIn("https://frenix.cn/products/chipmoe-62/plays/#drivers", readme)
        self.assertNotIn("CoverDesk 桌面助手", readme)
