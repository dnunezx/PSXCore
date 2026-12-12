#!/usr/bin/env python3
"""Normalize the MMCE close and directory status in a private driver build."""

import argparse
from pathlib import Path


def patch_function(source, start, end, old, new):
    first = source.index(start)
    last = source.index(end, first)
    function = source[first:last]
    if function.count(new) == 1:
        return source
    if function.count(old) != 1:
        raise ValueError(f"MMCEMAN source changed in {start}")
    return source[:first] + function.replace(old, new, 1) + source[last:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="Private MMCEMAN build directory")
    path = parser.parse_args().driver / "src" / "mmce_fs.c"
    source = path.read_text(encoding="utf-8")
    source = patch_function(
        source, "int mmce_fs_close(", "int mmce_fs_read(",
        "        res = rdbuf[0x4];",
        "        res = -(int)rdbuf[0x4];",
    )
    source = patch_function(
        source, "int mmce_fs_dread(", "int mmce_fs_getstat(",
        "    if (rdbuf[0x4] != 0) {",
        "    if (rdbuf[0x4] == 1) {\n"
        "        mmce_sio2_unlock();\n"
        "        return 0;\n"
        "    }\n"
        "    if (rdbuf[0x4] != 0) {",
    )
    path.write_text(source, encoding="utf-8")


if __name__ == "__main__":
    main()
