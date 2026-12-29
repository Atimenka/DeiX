#!/usr/bin/env python3
"""Emit only fixed USB-QEMU failure summaries; never copy serial/user data."""
import re
import sys
from pathlib import Path

PATTERN = re.compile(r"\[deix-usb-test\] phase=(startup|boot_1|setup|boot_2|verify_2) code=(\d{1,3})\Z")
REASONS = {
    2: "first USB boot did not reach kernel marker",
    3: "first boot did not report active RAM disk",
    4: "first boot did not report skipped ATA",
    5: "first boot reported ATA busy error",
    6: "setup did not report encryption enabled",
    8: "second USB boot did not reach kernel marker",
    9: "second boot did not report active RAM disk",
    10: "second boot reported ATA busy error",
    11: "first boot did not reach setup",
    12: "setup did not reach login",
    13: "setup did not reach CLI",
    14: "second boot did not return to setup",
    255: "test ended unexpectedly",
}
PHASES = {"startup": "startup", "boot_1": "first boot", "setup": "setup and login",
          "boot_2": "second boot", "verify_2": "second boot verification"}

def summarize(text):
    matches = [m for line in text.splitlines() if (m := PATTERN.fullmatch(line))]
    if not matches:
        return "No USB test metadata; process may have timed out or stopped before recording a result."
    phase, code_text = matches[-1].groups()
    code = int(code_text)
    if code == 0:
        return "USB script recorded success, but its CI step failed; inspect the CI step."
    reason = REASONS.get(code, "unrecognized error")
    return f"Phase: {PHASES[phase]}; exit code {code}; {reason}."

def main():
    path = Path(sys.argv[1]) if len(sys.argv) == 2 else None
    text = path.read_text(encoding="utf-8", errors="replace") if path and path.is_file() else ""
    print(f"::error title=USB QEMU test::{summarize(text)}")

if __name__ == "__main__":
    main()
