#!/usr/bin/env python3
"""Expose the tail of a failed host prototype test in GitHub annotations."""
import sys
from pathlib import Path

lines = Path(sys.argv[1]).read_text(encoding="utf-8", errors="replace").splitlines()
for line in lines[-16:]:
    text = line[:240].replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
    print(f"::error title=Dinit host test::{text}")
