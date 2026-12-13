# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
# RUN: llvm-readobj --sections %t.o | FileCheck %s --check-prefix=SECTION
# RUN: llvm-readelf -x .pto.sreg %t.o | FileCheck %s --check-prefix=DATA
# RUN: llvm-objcopy --dump-section .pto.sreg=%t.bin %t.o
# RUN: %python %S/../../../utils/linxv5/decode_pto_sreg.py %t.bin | FileCheck %s --check-prefix=DECODE
# RUN: llvm-mc -triple=linx64v5 -filetype=asm %s -o %t.roundtrip.s
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.roundtrip.s -o %t.roundtrip.o
# RUN: llvm-objcopy --dump-section .pto.sreg=%t.roundtrip.bin %t.roundtrip.o
# RUN: cmp %t.bin %t.roundtrip.bin
# RUN: clang --target=linx64v5 -c %s -o %t.clang.o
# RUN: llvm-readelf -x .pto.sreg %t.clang.o | FileCheck %s --check-prefix=DATA

# Experimental PTO SREG/UB transport. These directives emit non-executable
# 16-byte little-endian records and allocate no LinxV5 instruction encoding.
.pto.sdef 0, 0, 255, 0x11223344, 0x55667788, 0x99aabbcc
.pto.mcopy.ld 1, 2, 0, 1, 2, 3
.pto.mcopy.st 2, 3, 0, 4, 5, 6
.pto.tloads 3, 63, 17, 0, 8, 16
.pto.tstores 0, 62, 19, 0, 24, 32
.pto.swait 1, 4, 0, 9, 0, 0
.pto.sarrive 2, 5, 0, 2, 0, 0

# SECTION: Name: .pto.sreg
# SECTION: Type: SHT_PROGBITS
# SECTION-NOT: SHF_ALLOC
# SECTION: AddressAlignment: 16

# DATA:      Hex dump of section '.pto.sreg':
# DATA-NEXT: 0x00000000 010000ff 44332211 88776655 ccbbaa99
# DATA-NEXT: 0x00000010 02010200 01000000 02000000 03000000
# DATA-NEXT: 0x00000020 03020300 04000000 05000000 06000000
# DATA-NEXT: 0x00000030 04033f11 00000000 08000000 10000000
# DATA-NEXT: 0x00000040 05003e13 00000000 18000000 20000000
# DATA-NEXT: 0x00000050 06010400 09000000 00000000 00000000
# DATA-NEXT: 0x00000060 07020500 02000000 00000000 00000000

# DECODE: .pto.sdef 0, 0, 255, 287454020, 1432778632, 2578103244
# DECODE-NEXT: .pto.mcopy.ld 1, 2, 0, 1, 2, 3
# DECODE-NEXT: .pto.mcopy.st 2, 3, 0, 4, 5, 6
# DECODE-NEXT: .pto.tloads 3, 63, 17, 0, 8, 16
# DECODE-NEXT: .pto.tstores 0, 62, 19, 0, 24, 32
# DECODE-NEXT: .pto.swait 1, 4, 0, 9, 0, 0
# DECODE-NEXT: .pto.sarrive 2, 5, 0, 2, 0, 0
