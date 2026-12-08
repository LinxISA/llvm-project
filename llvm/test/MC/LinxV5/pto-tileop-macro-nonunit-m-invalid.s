# RUN: split-file %s %t
# RUN: not llvm-mc -triple=linx64v5 -filetype=obj %t/unit-acc.s -o %t/unit-acc.o 2>%t/unit-acc.err
# RUN: FileCheck %s --check-prefix=PARSE < %t/unit-acc.err
# RUN: not llvm-mc -triple=linx64v5 -filetype=obj %t/unit-bias.s -o %t/unit-bias.o 2>%t/unit-bias.err
# RUN: FileCheck %s --check-prefix=PARSE < %t/unit-bias.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/last.s -o %t/last.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/last.o >%t/last.out 2>%t/last.err
# RUN: FileCheck %s --check-prefix=LAST < %t/last.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/last.err

# An explicit nonunit encoding must reject M=1. A register dimension must not
# bypass the existing last-use checks.
# PARSE: error:
# LAST: BSTART.TGEMVMX.BIAS
# ERROR: has no complete macro instruction form

#--- unit-acc.s
TGEMV_MX_ACC <Encoding=E5, M=1, N=32, K=32, FP16>, U#1, U#2, T#1, ->M<2KB>
#--- unit-bias.s
TGEMV_MX_BIAS <Encoding=E2, M=1, N=32, K=32, e4m3>, T#2, N#1, U#1, M#1, T#1, ->U<2KB>
#--- last.s
BSTART.TGEMVMX.BIAS e4m3
B.DIM a1, 0, ->lb0
B.IOT t#2, n#1
B.IOT u#1, m#1
B.IOT t#1, ->u<2KB>
