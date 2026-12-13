# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
# RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
# RUN: %python %S/../../../utils/linxv5/verify_tile_macro_replay.py llvm-mc llvm-objdump llvm-objcopy %s
# Exact catalog groupings must win over the legacy IOT compaction fallback.
# Preserve split/combined bindings, reuse, dimensions and optional parameters
# when assembling the printed macro back into physical instructions.
.text

# tmov-split
BSTART.TLSU TMOV, FP32
B.IOT t#1, mask=1111
B.IOT mask=1111, last, ->u<8KB>
# CHECK: TMOV{{ +}}<FP32>

# tmov-combined
BSTART.TLSU TMOV, FP32
B.IOT t#1, mask=1111, last, ->u<8KB>
# CHECK: TMOV{{ +}}<Encoding=E1, FP32>

# tmov-case-0138-original
BSTART.TMOV	FP32
B.DATR	NORM.normal, Zero
C.B.DIMI	64, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	64, 	->lb2
B.IOT	t#1.reuse, mask=1111, last, 	->u<8KB>
# CHECK: TMOV{{ +}}<Encoding=E1, FP32, Col=64

# mgather-combined
BSTART.TLSU MGATHER, FP32
C.B.DIMI 1, ->lb0
C.B.DIMI 1, ->lb1
C.B.DIMI 1, ->lb2
B.IOR [a0], []
B.IOT t#1, mask=1111, last, ->t<512B>
# CHECK: MGATHER{{ +}}<Encoding=E1,

# mscatter-combined
BSTART.TLSU MSCATTER, FP32
C.B.DIMI 1, ->lb0
C.B.DIMI 1, ->lb1
C.B.DIMI 1, ->lb2
B.IOR [a0], []
B.IOT u#1, t#1, mask=1111, last
# CHECK: MSCATTER{{ +}}<Encoding=E1,

# mgather-mask-case-0573-original
BSTART.MGATHER.MASK	FP16
B.DATR	NORM.normal, Null
C.B.DIMI	16, 	->lb0
C.B.DIMI	16, 	->lb1
C.B.DIMI	16, 	->lb2
B.IOT	t#1.reuse, u#1.reuse, mask=1111, last, 	->t<512B>
B.IOR	[a0], []
# CHECK: MGATHER_MASK{{ +}}<Encoding=E1,

# tsel-case-0096-original
BSTART.TEPL	TSEL, S32
B.DATR	NORM.normal, Zero
C.B.DIMI	1, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	1, 	->lb2
B.IOT	u#3.reuse, t#6.reuse, mask=1111, last, 	->t<128B>
B.IOR	[a2], []
# CHECK: TSEL{{ +}}<Encoding=E3,

# tgemvmx-case-0517-original
BSTART.TGEMVMX	e4m3
B.DATR	FP16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM	a1, 0, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	32, 	->lb2
B.IOT	t#1, m#1, mask=1111
B.IOT	u#1, mask=1111, last, 	->n<2KB>
# CHECK: TGEMV_MX{{ +}}<Encoding=E2, M=a1,

# tmatmul-case-0472-original
BSTART.TMATMUL	S8
B.DATR	S8, byte0, CCTRL.None, RNE, nosat
B.FPATR	PreQuantMode=VREQ8, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM	a4, 0, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	32, 	->lb2
B.IOT	t#1, u#1, mask=1111
B.IOT	m#1, mask=1111
B.IOT	mask=1111, last, 	->n<1KB>
# CHECK: TMATMUL{{ +}}<Encoding=E4, M=a4,

# tmatmul-acc-case-0562-original
BSTART.TMATMUL.ACC	FP16
B.DATR	FP16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=1
B.DIM	a0, 0, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	32, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOS	S1.reuse, mask=1111
B.IOT	u#1, u#2, mask=1111, last, 	->t<4KB>
# CHECK: TMATMUL_ACC{{ +}}<Encoding=E9, M=a0,

# Regression: the explicit emitted-tail encoding names the packed transport
# roles even when the generic default form shares its physical grouping.
BSTART.TMATMULMX.ACC	e4m3
B.DATR	e4m3, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	32, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	32, 	->lb2
B.IOT	u#1, t#2, mask=1111
B.IOT	m#1, u#3, mask=1111
B.IOT	n#1, mask=1111, last, 	->t<4KB>
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E10, M=32, N=32, K=32, e4m3, CCTRL=None>, N#1, U#1, T#2, M#1, U#3, ->T<4KB>

# The same emitted-tail grouping with scalar prequantization.
BSTART.TMATMULMX.ACC	e4m3
B.DATR	e4m3, byte0, CCTRL.None, RNE, nosat
B.FPATR	PreQuantMode=QF322B8_PRE, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	32, 	->lb0
C.B.DIMI	32, 	->lb1
C.B.DIMI	32, 	->lb2
B.IOT	u#1, t#2, mask=1111
B.IOT	m#1, u#3, mask=1111
B.IOT	n#1, mask=1111, last, 	->t<1KB>
B.IOR	[a1], []
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E10, M=32, N=32, K=32, e4m3, RNE, PreMode=24, CCTRL=None>, N#1, U#1, T#2, M#1, U#3, a1, ->T<1KB>
