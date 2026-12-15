# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | FileCheck %s --check-prefix=PHYS
# RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s --check-prefix=MACRO
# RUN: %python %S/../../../utils/linxv5/verify_tile_macro_replay.py llvm-mc llvm-objdump llvm-objcopy %s

# A full-shape Local operation with an exact M32 capacity omits all three
# shape commands together with the retired direct-layout B.DATR.
TADD <Row=32, Col=2, BF16, CUBE_M32>, T#1, T#2, ->T<128B>
# PHYS: BSTART.TEPL TADD, BF16
# PHYS-NOT: B.DATR
# PHYS-NOT: ->lb0
# PHYS-NOT: ->lb1
# PHYS-NOT: ->lb2
# PHYS: B.IOT
# MACRO: TADD{{ +}}<Row=32, Col=2, BF16>

# A one-column tail remains explicit because ValidCol differs from the
# capacity-derived physical two-column shape.
TADD <Row=32, Col=2, ValidCol=1, BF16, CUBE_M32>, T#1, T#2, ->T<128B>
# PHYS: BSTART.TEPL TADD, BF16
# PHYS-NOT: B.DATR
# PHYS: C.B.DIMI 1,{{.*}}->lb0
# PHYS-NOT: ->lb1
# PHYS-NOT: ->lb2
# PHYS: B.IOT
# MACRO: TADD{{ +}}<Row=32, Col=2, ValidCol=1, BF16>

# ValidRow is independent. A single-row tail keeps LB1 while M32 Col and the
# matching ValidCol remain implicit.
TADD <Row=32, Col=2, ValidRow=1, BF16, CUBE_M32>, T#1, T#2, ->T<128B>
# PHYS: BSTART.TEPL TADD, BF16
# PHYS-NOT: B.DATR
# PHYS-NOT: ->lb0
# PHYS: C.B.DIMI 1,{{.*}}->lb1
# PHYS-NOT: ->lb2
# PHYS: B.IOT
# MACRO: TADD{{ +}}<Row=32, Col=2, ValidRow=1, BF16>

# M16 is not the missing-LB2 default. Its physical Col remains explicit even
# when both valid extents cover the complete Local destination.
TADD <Row=16, Col=4, BF16, CUBE_M16>, T#1, T#2, ->T<128B>
# PHYS: BSTART.TEPL TADD, BF16
# PHYS-NOT: B.DATR
# PHYS-NOT: ->lb0
# PHYS-NOT: ->lb1
# PHYS: C.B.DIMI 4,{{.*}}->lb2
# PHYS: B.IOT
# MACRO: TADD{{ +}}<Row=16, Col=4, BF16>

# Source-shaped conversion and reduction schemas retain their dimensions.
# Their Row/Col describe consumed operands rather than a proven ordinary
# Local output geometry.
TCVT <Row=32, Col=2, BF16>, T#1, ->T<128B>
# PHYS: BSTART.TEPL TCVT, BF16
# PHYS: C.B.DIMI 2,{{.*}}->lb0
# PHYS: C.B.DIMI 32,{{.*}}->lb1
# PHYS: C.B.DIMI 2,{{.*}}->lb2
# PHYS: B.IOT
# MACRO: TCVT{{ +}}<Col=2, ValidRow=32, BF16>

TROWMAX <Row=32, Col=2, BF16>, T#1, ->T<128B>
# PHYS: BSTART.TEPL TROWMAX, BF16
# PHYS: C.B.DIMI 2,{{.*}}->lb0
# PHYS: C.B.DIMI 32,{{.*}}->lb1
# PHYS: C.B.DIMI 2,{{.*}}->lb2
# PHYS: B.IOT
# MACRO: TROWMAX{{ +}}<Row=32, Col=2, BF16>

# Shared destinations retain all rectangular dimensions. TSTORE takes valid
# extents from its source descriptor and retains physical Col as LB2. Its
# memory pitch is not evidence that the source Tile has the same physical Col.
TLOAD <Row=32, Col=2, BF16>, [base=a0, stride=a1], ->S0<128B>
# PHYS: BSTART.TLOAD BF16
# PHYS: C.B.DIMI 2,{{.*}}->lb0
# PHYS: C.B.DIMI 32,{{.*}}->lb1
# PHYS: C.B.DIMI 2,{{.*}}->lb2
# MACRO: TLOAD{{ +}}<Row=32, Col=2, BF16>

TSTORE <Row=32, Col=2, BF16>, T#1, [base=a0, stride=a1]
# PHYS: BSTART.TSTORE BF16
# PHYS-NOT: ->lb0
# PHYS-NOT: ->lb1
# PHYS: C.B.DIMI 2,{{.*}}->lb2
# MACRO: TSTORE{{ +}}<Col=2, BF16>

# Matrix unit dimensions retain their established omission rule.
TGEMV <M=1, N=8, K=16, BF16>, T#1, T#2, ->T<128B>
# PHYS: BSTART.TGEMV BF16
# PHYS-NOT: ->lb0
# PHYS: C.B.DIMI 8,{{.*}}->lb1
# PHYS: C.B.DIMI 16,{{.*}}->lb2
# MACRO: TGEMV{{ +}}<M=1, N=8, K=16, BF16>

# Conversion B.DATR supplies the Local M. M16 keeps physical Col in LB2;
# M32 TLOAD derives Col from destination capacity, while M32 TSTORE retains
# source physical Col because its capacity is descriptor state.
TLOAD <Row=16, FP32, ND2M16, Zero>, [base=a1, stride=a2], ->T<1KB>
# PHYS: BSTART.TLOAD FP32
# PHYS: B.DATR ND2M16.normal, Zero
# PHYS: C.B.DIMI 16,{{.*}}->lb2
# MACRO: TLOAD{{ +}}<Row=16, FP32, ND2M16, Zero>

TSTORE <Row=16, FP32, M162ND>, T#1, [base=a0, stride=a2]
# PHYS: BSTART.TSTORE FP32
# PHYS: B.DATR M162ND.normal, Null
# PHYS: C.B.DIMI 16,{{.*}}->lb2
# MACRO: TSTORE{{ +}}<Row=16, FP32, M162ND>

TLOAD <Row=32, Col=16, FP32, ND2M32, Zero>, [base=a1, stride=a2], ->T<2KB>
# PHYS: BSTART.TLOAD FP32
# PHYS: B.DATR ND2M32.normal, Zero
# PHYS-NOT: ->lb2
# PHYS: B.IOR
# MACRO: TLOAD{{ +}}<Row=32, Col=16, FP32, ND2M32, Zero>

TSTORE <Row=32, Col=16, FP32, M322ND>, T#1, [base=a0, stride=a2]
# PHYS: BSTART.TSTORE FP32
# PHYS: B.DATR M322ND.normal, Null
# PHYS: C.B.DIMI 16,{{.*}}->lb2
# MACRO: TSTORE{{ +}}<Row=32, Col=16, FP32, M322ND>


# With no Col in the source, a rectangular transfer must use TSize and dtype.
TLOAD <Row=32, FP32, ND2M32, Zero>, [base=a1, stride=a2], ->T<2KB>
# PHYS: BSTART.TLOAD FP32
# PHYS: B.DATR ND2M32.normal, Zero
# PHYS-NOT: B.DIM
# PHYS: B.IOR
# MACRO: TLOAD{{ +}}<Row=32, Col=16, FP32, ND2M32, Zero>

TLOAD <Row=16, FP32, ND2M16, Zero>, [base=a1, stride=a2], ->T<2KB>
# PHYS: BSTART.TLOAD FP32
# PHYS: B.DATR ND2M16.normal, Zero
# PHYS-NEXT: C.B.DIMI 32,{{.*}}->lb2
# MACRO: TLOAD{{ +}}<Row=16, Col=32, FP32, ND2M16, Zero>
