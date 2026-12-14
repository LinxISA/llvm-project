#!/usr/bin/env python3
import struct
import sys

data = open(sys.argv[1], "rb").read()
assert len(data) % 2 == 0
words = [struct.unpack_from("<I", data, offset)[0]
         for offset in range(0, len(data) - 3, 2)]

# Exact block placement words from the source, including the direct B.MASK.
expected = [0x000042A3, 0x000040A3, 0x00004523, 0x000041A3,
            0x000042A3, 0x00004523]
found = [word for word in words if (word & 0xFFFFF07F) == 0x00004023]
assert found == expected, [hex(word) for word in found]

# Every B.IOT/B.IOS uses the new mask-free physical encoding. Their opcode is
# 0x13 and [11:9] must be reserved zero.
binders = [word for word in words if (word & 0x7F) == 0x13 and
           ((word >> 12) & 0x7) in (1, 2, 3, 4, 5, 6, 7)]
assert binders
assert all(((word >> 9) & 0x7) == 0 for word in binders), [hex(x) for x in binders]
