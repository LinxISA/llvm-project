# RUN: split-file %s %t
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/missing.s -o %t/missing.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/missing.o >%t/missing.out 2>%t/missing.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/missing.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/missing.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/extra.s -o %t/extra.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/extra.o >%t/extra.out 2>%t/extra.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/extra.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/extra.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/mask.s -o %t/mask.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/mask.o >%t/mask.out 2>%t/mask.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/mask.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/mask.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/last.s -o %t/last.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/last.o >%t/last.out 2>%t/last.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/last.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/last.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/post.s -o %t/post.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/post.o >%t/post.out 2>%t/post.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/post.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/post.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/dtype.s -o %t/dtype.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/dtype.o >%t/dtype.out 2>%t/dtype.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/dtype.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/dtype.err
# RUN: not llvm-mc -triple=linx64v5 -filetype=obj %t/explicit.s -o %t/explicit.o 2>%t/explicit.err
# RUN: FileCheck %s --check-prefix=PARSE < %t/explicit.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/local-transpose.s -o %t/local-transpose.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/local-transpose.o >%t/local-transpose.out 2>%t/local-transpose.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/local-transpose.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/local-transpose.err

# Incomplete groups, masks, last-use, dtype/scale mismatches and postprocessing
# must not be accepted by the single-scale compatibility alternatives.
# PHYSICAL: BSTART.TMATMULMX
# ERROR: has no complete macro instruction form
# PARSE-COUNT-10: error:

#--- missing.s
.text
BSTART.TMATMULMX	BF16
B.DATR	HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	128, 	->lb0
C.B.DIMI	128, 	->lb1
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOT	t#1, mask=1111, last, 	->u<16KB>
BSTOP

#--- extra.s
.text
BSTART.TMATMULMX	BF16
B.DATR	HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	128, 	->lb0
C.B.DIMI	128, 	->lb1
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOS	S1.reuse, mask=1111
B.IOT	t#1, m#1, mask=1111, last, 	->u<16KB>
BSTOP

#--- mask.s
.text
BSTART.TMATMULMX	BF16
B.DATR	HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	128, 	->lb0
C.B.DIMI	128, 	->lb1
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOS	S1.reuse, mask=1100
B.IOT	t#1, mask=1111, last, 	->u<16KB>
BSTOP

#--- last.s
.text
BSTART.TMATMULMX.ACC	e2m1x2
B.DATR	BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=1, CScaleEn=0
B.DIM	a0, 0, 	->lb0
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOT	u#2, t#1.reuse, mask=1111
B.IOT	u#8.reuse, mask=1111, 	->u<128B>
BSTOP

#--- post.s
.text
BSTART.TMATMULMX.ACC	e2m1x2
B.DATR	BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=1, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=1, CScaleEn=0
B.DIM	a0, 0, 	->lb0
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOT	u#2, t#1.reuse, mask=1111
B.IOT	u#8.reuse, mask=1111, last, 	->u<128B>
BSTOP

#--- dtype.s
.text
BSTART.TMATMULMX	BF16
B.DATR	BF16, byte0, CCTRL.None, RNONE, nosat
B.FPATR	PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=0, TransB=0, CScaleEn=0
C.B.DIMI	128, 	->lb0
C.B.DIMI	128, 	->lb1
B.DIM	zero, 256, 	->lb2
B.IOS	S0.reuse, mask=1111
B.IOS	S1.reuse, mask=1111
B.IOT	t#1, mask=1111, last, 	->u<16KB>
BSTOP

#--- explicit.s
TMATMUL_MX <Encoding=E8, BF16, BF16>, S0, S1, T#1, ->U<16KB>
TMATMUL_MX <Encoding=E9, BF16, HiF4x2>, S0, T#1, U#1, ->U<128B>
TMATMUL_MX_ACC <Encoding=E19, BF16, HiF4x2, RowMax=1>, S0, S1, U#1, M#1, ->T<16KB>
TMATMUL_MX_ACC <Encoding=E20, e2m1x2, BF16, PostMode=1>, S0, U#2, T#1, U#8, ->U<128B>
TMATMUL_MX <Encoding=E8, BF16, HiF4x2>, S0, T#1, ->U<16KB>
TMATMUL_MX_ACC <Encoding=E20, e2m1x2, BF16>, S0, U#2, T#1, U#8, M#1, ->U<128B>
TMATMUL_MX <Encoding=E8, BF16, HiF4x2, TransposeA>, S0, S1, T#1, ->U<16KB>
TMATMUL_MX <Encoding=E9, e2m1x2, BF16, TransposeA>, S0, T#1, U#1, ->U<128B>
TMATMUL_MX_ACC <Encoding=E19, BF16, HiF4x2, TransposeA>, S0, S1, U#1, M#1, ->T<16KB>
TMATMUL_MX_ACC <Encoding=E20, e2m1x2, BF16, TransposeA>, S0, U#2, T#1, U#8, ->U<128B>
#--- local-transpose.s
BSTART.TMATMULMX BF16
B.DATR HiF4x2, byte0, CCTRL.None, RNONE, nosat
B.FPATR PreQuantMode=NoQuant, ReluMode=None, GroupN=0, RowMaxEn=0, GroupMaxEn=0, RowMaxInit=0, MaxAbsEn=0, TransA=1, TransB=0, CScaleEn=0
C.B.DIMI 128, ->lb0
C.B.DIMI 128, ->lb1
B.DIM zero, 256, ->lb2
B.IOS S0, mask=1111
B.IOS S1, mask=1111
B.IOT T#1, mask=1111, last, ->U<16KB>
BSTOP
