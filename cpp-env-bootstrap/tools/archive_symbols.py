#!/usr/bin/env python3
"""归档调试符号文件，供崩溃分析使用。
用法: python archive_symbols.py <bin_dir> <out_dir>
"""
import os
import sys
import shutil
from pathlib import Path

def main():
    if len(sys.argv) != 3:
        print("usage: python archive_symbols.py <bin_dir> <out_dir>")
        return 1
    bin_dir = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    out_dir.mkdir(parents=True, exist_ok=True)

    count = 0
    for path in bin_dir.rglob("*"):
        if path.suffix.lower() in {".pdb", ".debug"}:
            dest = out_dir / path.name
            shutil.copy2(path, dest)
            print(f"archived: {path.name}")
            count += 1

    if count == 0:
        print("WARNING: no symbol files (.pdb/.debug) found")
    else:
        print(f"total {count} symbol files archived to {out_dir}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
