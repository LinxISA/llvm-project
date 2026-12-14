// RUN: not llvm-mc -triple=linx64v5 -filetype=obj %s -o /dev/null 2>&1 | FileCheck %s

B.MASK 0
B.MASK 16
B.MASK 15, INVALID

// CHECK-COUNT-3: error: Match Instruction Error!
