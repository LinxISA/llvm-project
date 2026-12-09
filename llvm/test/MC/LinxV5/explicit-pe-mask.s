# RUN: not llvm-mc -triple=linx64v5 %s 2>&1 | FileCheck %s

B.IOT mask=1000, last, ->t<128B>
B.IOS S0.reuse, mask=1111

# CHECK: error: PE mask operands have been removed
# CHECK: error: PE mask operands have been removed
