# RUN: not llvm-mc -triple=linx64v5 -filetype=obj %s -o /dev/null 2>&1 | FileCheck %s
# Direct Local CUBE layout codes are reserved. Local M is derived from the
# physical Row, Col, type and capacity instead of B.DATR.

BSTART.TEPL TADD, FP32
# CHECK: [[@LINE+1]]:8: error: unassigned layout code
B.DATR CUBE_M32.normal, Zero

BSTART.TEPL TADD, FP32
# CHECK: [[@LINE+1]]:8: error: unassigned layout code
B.DATR CUBE_M16.normal, Null
