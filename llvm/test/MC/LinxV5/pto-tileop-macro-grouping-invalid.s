# RUN: split-file %s %t
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/mask.s -o %t/mask.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/mask.o >%t/mask.out 2>%t/mask.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/mask.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/mask.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/last.s -o %t/last.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/last.o >%t/last.out 2>%t/last.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/last.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/last.err
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/extra.s -o %t/extra.o
# RUN: not llvm-objdump -d --no-show-raw-insn %t/extra.o >%t/extra.out 2>%t/extra.err
# RUN: FileCheck %s --check-prefix=PHYSICAL < %t/extra.out
# RUN: FileCheck %s --check-prefix=ERROR < %t/extra.err

# Exact grouping preference must not weaken mask, last-use or arity checks.
# PHYSICAL: BSTART.TMOV FP32
# ERROR: TileOp header 'BSTART.TLSU' at 0x0 has no complete macro instruction form

#--- mask.s
BSTART.TLSU TMOV, FP32
B.IOT t#1, mask=1111
B.IOT mask=1100, last, ->u<8KB>
BSTOP

#--- last.s
BSTART.TLSU TMOV, FP32
B.IOT t#1, mask=1111, ->u<8KB>
BSTOP

#--- extra.s
BSTART.TLSU TMOV, FP32
B.IOT t#1, u#1, mask=1111, last, ->u<8KB>
BSTOP
