# RUN: not llvm-mc -triple=linx64v5 %s 2>&1 | FileCheck %s

B.IOT mask=1111, last, ->T<128B>
B.IOS S7, mask=1111

# CHECK: error: PE mask operands have been removed
# CHECK: error: PE mask operands have been removed
