#!/usr/bin/env python3
"""Publish only private-VM self-test result lines as CI failure annotations.

Some CI environments cannot download artifacts; keep the failure diagnosable
without copying general serial output, which may include user input.
"""
import sys
from pathlib import Path

emitted = False
for filename in sys.argv[1:]:
    path = Path(filename)
    if not path.is_file():
        continue
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        offset = line.find("[vm-test]")
        if offset < 0:
            continue
        # Only known, explicitly generated VM test result/diagnostic prefixes.
        text = line[offset:]
        if not (text.startswith("[vm-test] PASS:") or text.startswith("[vm-test] FAIL:") or
                text.startswith("[vm-test] dinit policy test exit=")):
            continue
        text = text[:240].replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        print(f"::error title=Private VM test::{text}")
        emitted = True
if not emitted:
    print("::error title=Private VM test::No private VM result markers were found in the available logs")
