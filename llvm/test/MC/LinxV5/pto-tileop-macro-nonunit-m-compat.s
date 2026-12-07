# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
# RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
# RUN: %python %S/../../../utils/linxv5/verify_tile_macro_replay.py llvm-mc llvm-objdump llvm-objcopy %s

# Compatibility forms keep a register-sourced LB0 explicit in the macro.
# They do not infer the runtime value from preceding instructions.
.text

c.movi 3, ->a0
BSTART.TGEMVMX.ACC FP16
B.DATR FP16, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM a0, 0, ->lb0
C.B.DIMI 32, ->lb1
C.B.DIMI 32, ->lb2
B.IOT u#1, mask=1111
B.IOT u#2, t#1, mask=1111, last, ->m<2KB>
# CHECK: TGEMV_MX_ACC{{ +}}<Encoding=E5, M=a0, N=32, K=32, FP16, CCTRL=None>, U#1, U#2, T#1, ->M<2KB>

c.movi 3, ->a1
BSTART.TGEMVMX.BIAS e4m3
B.DATR e4m3, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM a1, 0, ->lb0
C.B.DIMI 32, ->lb1
C.B.DIMI 32, ->lb2
B.IOT t#2, n#1, mask=1111
B.IOT u#1, m#1, mask=1111
B.IOT t#1, mask=1111, last, ->u<2KB>
# CHECK: TGEMV_MX_BIAS{{ +}}<Encoding=E2, M=a1, N=32, K=32, e4m3, CCTRL=None>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>

# Scalar prequantization keeps its IOR operand and the register dimension.
BSTART.TGEMVMX.ACC e4m3
B.DATR e4m3, byte0, CCTRL.None, RNE, nosat
B.FPATR PreQuantMode=QF322B8_PRE, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
B.DIM a1, 0, ->lb0
C.B.DIMI 32, ->lb1
C.B.DIMI 32, ->lb2
B.IOT u#1, t#2, mask=1111
B.IOT t#1, u#2, mask=1111
B.IOT n#1, mask=1111, last, ->m<512B>
B.IOR [a3], []
# CHECK: TGEMV_MX_ACC{{ +}}<Encoding=E4, M=a1, N=32, K=32, e4m3, RNE, PreMode=24, CCTRL=None>, U#1, T#2, T#1, U#2, N#1, a3, ->M<512B>

# Explicit compatibility assembly accepts nonunit constants as existing
# TGEMV/TGEMV_MX extensions do, without implying architectural legality.
TGEMV_MX_ACC <Encoding=E5, M=2, N=32, K=32, FP16>, U#1, U#2, T#1, ->M<2KB>
# CHECK: TGEMV_MX_ACC{{ +}}<Encoding=E5, M=2, N=32, K=32, FP16>, U#1, U#2, T#1, ->M<2KB>
TGEMV_MX_BIAS <Encoding=E2, M=2, N=32, K=32, e4m3>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>
# CHECK: TGEMV_MX_BIAS{{ +}}<Encoding=E2, M=2, N=32, K=32, e4m3>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>

# Unit M retains the original forms and must not match a NonUnitM extension.
TGEMV_MX_ACC <M=1, N=32, K=32, FP16>, U#1, U#2, T#1, ->M<2KB>
# CHECK: TGEMV_MX_ACC{{ +}}<M=1, N=32, K=32, FP16>, U#1, U#2, T#1, ->M<2KB>
TGEMV_MX_BIAS <M=1, N=32, K=32, e4m3>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>
# CHECK: TGEMV_MX_BIAS{{ +}}<M=1, N=32, K=32, e4m3>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>
