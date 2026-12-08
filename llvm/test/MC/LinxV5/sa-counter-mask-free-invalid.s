# RUN: not llvm-mc -triple=linx64v5 %s 2>&1 | FileCheck %s
# RUN: not clang --target=linx64v5 -c %s -o %t 2>&1 | FileCheck %s

B.IOT mask=1111, last, ->T<128B>
B.IOS S7, mask=1111
SA.OPEN S7, r3
SA.CLOSE S7

# CHECK: error: PE mask operands have been removed
# CHECK: error: PE mask operands have been removed
# CHECK: error: Match Instruction Error!
# CHECK: error: Match Instruction Error!
