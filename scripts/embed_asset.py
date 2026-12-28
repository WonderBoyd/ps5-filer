#!/usr/bin/env python3
"""Embed a binary file into a C source/header pair for build-time linking."""
import os
import sys


def main():
    if len(sys.argv) != 5:
        sys.exit("usage: embed_asset.py <input_file> <output_c> <output_h> <symbol_name>")

    input_path, out_c, out_h, symbol = sys.argv[1:5]
    with open(input_path, "rb") as f:
        data = f.read()

    os.makedirs(os.path.dirname(os.path.abspath(out_c)), exist_ok=True)
    os.makedirs(os.path.dirname(os.path.abspath(out_h)), exist_ok=True)

    with open(out_h, "w", encoding="utf-8") as h:
        h.write("#pragma once\n")
        h.write("#include <stddef.h>\n\n")
        h.write(f"extern const unsigned char {symbol}[];\n")
        h.write(f"extern const size_t {symbol}_len;\n")

    with open(out_c, "w", encoding="utf-8") as c:
        c.write(f'#include "{os.path.basename(out_h)}"\n\n')
        c.write(f"const unsigned char {symbol}[] = {{\n")
        for i in range(0, len(data), 16):
            chunk = data[i : i + 16]
            line = ", ".join(f"0x{b:02x}" for b in chunk)
            c.write(f"    {line},\n")
        c.write("};\n")
        c.write(f"const size_t {symbol}_len = sizeof({symbol});\n")


if __name__ == "__main__":
    main()
