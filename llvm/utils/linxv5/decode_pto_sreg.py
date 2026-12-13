#!/usr/bin/env python3
"""Decode experimental PTO SREG/UB records extracted from an ELF object."""

import argparse
import struct
import sys


RECORD = struct.Struct("<BBBBIII")
OPCODES = {
    1: "sdef",
    2: "mcopy.ld",
    3: "mcopy.st",
    4: "tloads",
    5: "tstores",
    6: "swait",
    7: "sarrive",
}


def main() -> int:
    parser = argparse.ArgumentParser(
        description="decode a raw .pto.sreg section")
    parser.add_argument("input", help="raw section extracted with llvm-objcopy")
    args = parser.parse_args()

    with open(args.input, "rb") as stream:
        data = stream.read()
    if len(data) % RECORD.size:
        print(f"error: size {len(data)} is not a multiple of {RECORD.size}",
              file=sys.stderr)
        return 1

    for offset in range(0, len(data), RECORD.size):
        opcode, pe, sreg, aux, a, b, c = RECORD.unpack_from(data, offset)
        name = OPCODES.get(opcode)
        if name is None:
            print(f"error: unknown opcode {opcode} at offset {offset}",
                  file=sys.stderr)
            return 1
        print(f".pto.{name} {pe}, {sreg}, {aux}, {a}, {b}, {c}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
