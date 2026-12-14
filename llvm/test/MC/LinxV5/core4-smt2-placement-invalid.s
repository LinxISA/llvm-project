# RUN: not llvm-mc -triple=linx64v5 -mattr=+core4-smt2-placement %s 2>&1 | FileCheck %s

.text

B.MASK 5
# CHECK: error: B.MASK requires an active Tile block

BSTART.TEPL TADD, FP32
B.IOT t#1, mask=0000, last, ->t<128B>
# CHECK: error: Core4 placement mask must be in 1..15

BSTART.TEPL TADD, FP32
B.IOT t#1, mask=0101, last, ->t<128B>
B.IOT t#1, mask=1010, last
# CHECK: error: B.IOT/B.IOS placement does not match B.MASK

BSTART.TEPL TADD, FP32
B.IOT t#1, mask=0101, last, ->t<128B>
B.MASK 5
# CHECK: error: B.MASK may appear only once in a Tile block

TADD <Row=32, Col=1, FP32, PEMask=0>, T#1, T#1, ->T<128B>
# CHECK: error: TileOp operands/configuration do not match any exact PTO 0.59 form

TADD <Row=32, Col=1, FP32, PEMask=16>, T#1, T#1, ->T<128B>
# CHECK: error: TileOp operands/configuration do not match any exact PTO 0.59 form
