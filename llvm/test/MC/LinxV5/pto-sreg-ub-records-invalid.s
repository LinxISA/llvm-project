# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_PE=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=PE
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_S=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=SREG
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_AUX=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=AUX
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_WORD=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=WORD
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_WAIT=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=WAIT
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_MCOPY=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=MCOPY
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_LOCAL=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=LOCAL
# RUN: not llvm-mc -triple=linx64v5 -defsym=BAD_NAME=1 %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=NAME
# RUN: not llvm-mc -triple=linx64v5be %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=ENDIAN

.ifdef BAD_PE
.pto.sdef 4, 0, 0, 0, 0, 0
.endif
.ifdef BAD_S
.pto.sdef 0, 64, 0, 0, 0, 0
.endif
.ifdef BAD_AUX
.pto.sdef 0, 0, 256, 0, 0, 0
.endif
.ifdef BAD_WORD
.pto.sdef 0, 0, 0, 0x100000000, 0, 0
.endif
.ifdef BAD_WAIT
.pto.swait 0, 0, 1, 1, 0, 0
.endif
.ifdef BAD_MCOPY
.pto.mcopy.ld 0, 0, 1, 0, 0, 0
.endif
.ifdef BAD_LOCAL
.pto.tloads 0, 0, 0, 1, 0, 0
.endif
.ifdef BAD_NAME
.pto.unknown 0, 0, 0, 0, 0, 0
.endif
.ifndef BAD_PE
.ifndef BAD_S
.ifndef BAD_AUX
.ifndef BAD_WORD
.ifndef BAD_WAIT
.ifndef BAD_MCOPY
.ifndef BAD_LOCAL
.ifndef BAD_NAME
.pto.sdef 0, 0, 0, 0, 0, 0
.endif
.endif
.endif
.endif
.endif
.endif
.endif
.endif

# PE: PTO SREG issuer PE must be in range 0..3
# SREG: PTO SREG index must be in range 0..63
# AUX: PTO SREG aux must be in range 0..255
# WORD: PTO SREG word must be in range 0..4294967295
# WAIT: PTO SREG wait/arrive requires aux, b, and c to be zero
# MCOPY: PTO SREG MCOPY requires aux to be zero
# LOCAL: PTO SREG local movement requires a to be zero
# NAME: unknown experimental PTO SREG directive
# ENDIAN: experimental PTO SREG records require little-endian LinxV5 ELF64
