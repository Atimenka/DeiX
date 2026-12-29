#!/usr/bin/env python3
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from annotate_usb_test import summarize

class SummaryTest(unittest.TestCase):
    def test_failure_and_last_event(self):
        self.assertIn("second USB boot did not reach kernel marker", summarize(
            "[deix-usb-test] phase=boot_1 code=2\n[deix-usb-test] phase=boot_2 code=8\n"))
    def test_no_serial_disclosure_or_command_injection(self):
        out = summarize("password secret\n::error::evil\n[deix-usb-test] phase=boot_2 code=8\n")
        self.assertNotIn("password", out); self.assertNotIn("::", out)
        self.assertNotIn("secret", summarize("[deix-usb-test] phase=secret code=8\n"))
        self.assertIn("No USB test metadata", summarize("password secret"))
    def test_unexpected_or_inconsistent_result(self):
        self.assertIn("unrecognized", summarize("[deix-usb-test] phase=setup code=99"))
        self.assertIn("recorded success", summarize("[deix-usb-test] phase=setup code=0"))
    def test_scenario_records_unexpected_start_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "scenario.log"
            env = dict(os.environ, PATH=tmp, DEIX_USB_LOG=str(log), DEIX_USB_ERR=str(Path(tmp)/"qemu.err"))
            script = Path(__file__).with_name("qemu_scenario_usb.py")
            result = subprocess.run([sys.executable, str(script)], env=env, capture_output=True, text=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("phase=boot_1 code=255", log.read_text())
            self.assertIn("test ended unexpectedly", summarize(log.read_text()))

    def test_scenario_records_success_for_both_synthetic_boots(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake = Path(tmp) / "qemu-system-x86_64"
            fake.write_text("#!"+sys.executable+"\n" +
                "import sys, time\n" +
                "sys.stdout.write('mini kernel booted successfully!\\n[ramdisk] active\\nATA disk: not used\\n[loginui] графический вход, создание учётки: true\\n[loginui] шифрование тома включено (XTS-AES-256)\\nWelcome to DeiX, alice!\\nWelcome to DeiX CLI\\n')\n" +
                "sys.stdout.flush()\nwhile True: time.sleep(1)\n")
            fake.chmod(0o755)
            log = Path(tmp) / "scenario.log"
            env = dict(os.environ, PATH=tmp, DEIX_USB_LOG=str(log), DEIX_USB_ERR=str(Path(tmp)/"qemu.err"))
            script = Path(__file__).with_name("qemu_scenario_usb.py")
            result = subprocess.run([sys.executable, str(script)], env=env, capture_output=True, text=True, timeout=15)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("phase=verify_2 code=0", log.read_text())
            self.assertIn("recorded success", summarize(log.read_text()))

    def test_cli_missing_and_fixed_annotation(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "serial.log"
            p.write_text("sensitive\n[deix-usb-test] phase=boot_2 code=8\n")
            cmd = [sys.executable, str(Path(__file__).with_name("annotate_usb_test.py")), str(p)]
            r = subprocess.run(cmd, check=True, capture_output=True, text=True)
            self.assertTrue(r.stdout.startswith("::error title=USB QEMU test::"))
            self.assertNotIn("sensitive", r.stdout)
            p.unlink(); r = subprocess.run(cmd, check=True, capture_output=True, text=True)
            self.assertIn("No USB test metadata", r.stdout)

if __name__ == "__main__":
    unittest.main()
