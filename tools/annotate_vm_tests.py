#!/usr/bin/env python3
"""Publish only private-VM self-test result lines as CI failure annotations.

Some CI environments cannot download artifacts; keep the failure diagnosable
without copying general serial output, which may include user input.
"""
import re
import subprocess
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
                text.startswith("[vm-test] dinit policy test exit=") or
                text.startswith("[vm-test] private invalid opcode rip=")):
            continue
        text = text[:240].replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        print(f"::error title=Private VM test::{text}")
        # The Dinit test ELF uses this fixed PIE base. Show instructions from
        # the exact built ELF, not user memory; other private tests may have a
        # different image, so this is only a diagnostic candidate.
        match = re.fullmatch(r"\[vm-test\] private invalid opcode rip=(0x[0-9a-f]+)", text)
        binary = Path("build/private_dinit_policy_test.elf")
        if match and binary.is_file():
            offset = int(match.group(1), 16) - 0x8000000000
            if 0 <= offset < binary.stat().st_size:
                disasm = subprocess.run(["objdump", "-d", f"--start-address={offset}",
                                         f"--stop-address={offset + 24}", str(binary)],
                                        capture_output=True, text=True, check=False)
                for insn in disasm.stdout.splitlines():
                    if re.match(r"\s*[0-9a-f]+:\s", insn):
                        clean = insn.strip().replace("%", "%25")[:200]
                        print(f"::error title=Dinit ELF candidate disassembly::{clean}")
        emitted = True
if not emitted:
    print("::error title=Private VM test::No private VM result markers were found in the available logs")
