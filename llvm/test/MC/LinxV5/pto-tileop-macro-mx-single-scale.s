# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
# RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
# RUN: python3 %S/../../../utils/linxv5/verify_tile_macro_replay.py llvm-mc llvm-objdump llvm-objcopy %s

# These forms cover the exact MX binder layouts emitted with one scale source.
# The names describe transport roles: the byte stream does not retain original
# matrix-storage provenance.
.text

BSTART.TMATMULMX BF16
B.DATR HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI 128, ->lb0
C.B.DIMI 128, ->lb1
B.DIM zero, 256, ->lb2
B.IOS S0.reuse, mask=1111
B.IOS S1.reuse, mask=1111
B.IOT T#1, mask=1111, last, ->U<16KB>
# CHECK: TMATMUL_MX{{ +}}<Encoding=E8, M=128, N=128, K=256, BF16, HiF4x2, CCTRL=None>, S0.reuse, S1.reuse, T#1, ->U<16KB>

BSTART.TMATMULMX.ACC BF16
B.DATR HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI 128, ->lb0
C.B.DIMI 128, ->lb1
B.DIM zero, 256, ->lb2
B.IOS S0.reuse, mask=1111
B.IOS S1.reuse, mask=1111
B.IOT U#1, M#1, mask=1111, last, ->T<16KB>
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E19, M=128, N=128, K=256, BF16, HiF4x2, CCTRL=None>, S0.reuse, S1.reuse, U#1, M#1, ->T<16KB>

BSTART.TMATMULMX e2m1x2
B.DATR BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=1, CScaleEn=0
C.B.DIMI 128, ->lb0
B.DIM zero, 256, ->lb2
B.IOS S0.reuse, mask=1111
B.IOT T#1.reuse, U#1.reuse, mask=1111, last, ->U<128B>
# CHECK: TMATMUL_MX{{ +}}<Encoding=E9, M=128, K=256, e2m1x2, BF16, TransposeB, CCTRL=None>, S0.reuse, T#1.reuse, U#1.reuse, ->U<128B>

BSTART.TMATMULMX.ACC e2m1x2
B.DATR BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=1, CScaleEn=0
C.B.DIMI 128, ->lb0
B.DIM zero, 256, ->lb2
B.IOS S0.reuse, mask=1111
B.IOT U#2, T#1.reuse, mask=1111
B.IOT U#8.reuse, mask=1111, last, ->U<128B>
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E20, M=128, K=256, e2m1x2, BF16, TransposeB, CCTRL=None>, S0.reuse, U#2, T#1.reuse, U#8.reuse, ->U<128B>

TMATMUL_MX <Encoding=E8, M=128, N=128, K=256, BF16, HiF4x2>, S0.reuse, S1.reuse, T#1, ->U<16KB>
TMATMUL_MX_ACC <Encoding=E19, M=128, N=128, K=256, BF16, HiF4x2>, S0.reuse, S1.reuse, U#1, M#1, ->T<16KB>
TMATMUL_MX <Encoding=E9, M=128, K=256, e2m1x2, BF16, TransposeB>, S0.reuse, T#1.reuse, U#1.reuse, ->U<128B>
TMATMUL_MX_ACC <Encoding=E20, M=128, K=256, e2m1x2, BF16, TransposeB>, S0.reuse, U#2, T#1.reuse, U#8.reuse, ->U<128B>

# Register-valued M is retained without inferring a runtime value.

BSTART.TMATMULMX.ACC	BF16
B.DATR	HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM	a0, 0, 	->lb0
C.B.DIMI	128, 	->lb1
C.B.DIMI	128, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOS	S1.reuse, mask=1111
B.IOT	u#1, m#1, mask=1111, last, 	->t<16KB>
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E19, M=a0, N=128, K=128, BF16, HiF4x2, CCTRL=None>, S0.reuse, S1.reuse, U#1, M#1, ->T<16KB>

BSTART.TMATMULMX.ACC	e2m1x2
B.DATR	BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=1, CScaleEn=0
B.DIM	a0, 0, 	->lb0
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOT	u#2, t#1.reuse, mask=1111
B.IOT	u#8.reuse, mask=1111, last, 	->u<128B>
# CHECK: TMATMUL_MX_ACC{{ +}}<Encoding=E20, M=a0, K=256, e2m1x2, BF16, TransposeB, CCTRL=None>, S0.reuse, U#2, T#1.reuse, U#8.reuse, ->U<128B>
