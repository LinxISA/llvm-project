# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | FileCheck %s --check-prefix=PHYS
# RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s --check-prefix=PHYS
# RUN: llvm-objdump -s -j .text %t | FileCheck %s --check-prefix=BYTES

BSTART.TMOV DTYPE_NONE
B.IOT last, ->T<0B>
BSTART.TMOV DTYPE_NONE
B.IOT last, ->U<0B>
BSTART.TMOV DTYPE_NONE
B.IOT last, ->M<0B>
BSTART.TMOV DTYPE_NONE
B.IOT last, ->N<0B>

# PHYS: BSTART.TMOV DTYPE_NONE
# PHYS-NEXT: B.IOT last, ->t<0B>
# PHYS-NEXT: BSTART.TMOV DTYPE_NONE
# PHYS-NEXT: B.IOT last, ->u<0B>
# PHYS-NEXT: BSTART.TMOV DTYPE_NONE
# PHYS-NEXT: B.IOT last, ->m<0B>
# PHYS-NEXT: BSTART.TMOV DTYPE_NONE
# PHYS-NEXT: B.IOT last, ->n<0B>
# BYTES: 811121f8 13600800 811121f8 93600800
# BYTES: 811121f8 13610800 811121f8 93610800

# RUN: not llvm-mc -triple=linx64v5 -filetype=obj %S/Inputs/biot-zero-size-pad-invalid.s -o /dev/null 2>&1 | FileCheck %S/Inputs/biot-zero-size-pad-invalid.s
