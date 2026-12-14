# RUN: llvm-mc -triple=linx64v5 -mattr=+core4-smt2-placement -filetype=obj %s -o %t.o
# RUN: llvm-objdump -d --mattr=+core4-smt2-placement --no-show-raw-insn %t.o | FileCheck %s
# RUN: llvm-objcopy --dump-section=.text=%t.bin %t.o -
# RUN: %python %S/Inputs/verify-core4-smt2-placement.py %t.bin

.text

# Tile macro path: non-default placement becomes one B.MASK immediately after
# BSTART, and every physical B.IOT encodes zero in its reserved [11:9] field.
TADD <Row=32, Col=1, FP32, PEMask=5>, T#1, T#1, ->T<128B>
TROWMAX <Row=32, Col=1, FP32, PEMask=1>, T#1, ->T<128B>
TLOAD <Row=32, Col=1, FP32, PEMask=10>, [base=a0, stride=a1], ->T<128B>
TSTORE <Row=32, Col=1, FP32, PEMask=3>, T#1, [base=a0, stride=a1]

# The default placement emits no B.MASK.
TADD <Row=32, Col=1, FP32>, T#1, T#1, ->T<128B>

# Direct bundle path used by current TileOP inline assembly. The first legacy
# binder carries the semantic placement, which is moved to B.MASK. Later
# binders may repeat it; their encoded PEMode is zero.
BSTART.TMOV FP32
B.IOT t#1, mask=0101, last
B.IOS mask=0101, ->S0<128B>

# New source may already emit B.MASK and use canonical placeholder binders.
BSTART.TMOV FP32
B.MASK 10
B.IOS S0.reuse, mask=1111
B.IOT mask=1111, last, ->t<128B>

# CHECK: BSTART.TEPL TADD, FP32
# CHECK-NEXT: B.MASK 5
# CHECK: B.IOT t#1, t#1, mask=1111, last, ->t<128B>
# CHECK: BSTART.TEPL TROWMAX, FP32
# CHECK-NEXT: B.MASK 1
# CHECK: BSTART.TLOAD FP32
# CHECK-NEXT: B.MASK 10
# CHECK: BSTART.TSTORE FP32
# CHECK-NEXT: B.MASK 3
# CHECK: BSTART.TEPL TADD, FP32
# CHECK-NOT: B.MASK 15
# CHECK: BSTART.TMOV FP32
# CHECK-NEXT: B.MASK 5
# CHECK: B.IOT t#1, mask=1111, last
# CHECK: B.IOS mask=1111, ->S0<128B>
# CHECK: BSTART.TMOV FP32
# CHECK-NEXT: B.MASK 10
# CHECK: B.IOS S0.reuse, mask=1111
# CHECK: B.IOT mask=1111, last, ->t<128B>
