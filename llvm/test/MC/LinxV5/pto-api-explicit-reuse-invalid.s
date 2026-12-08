# RUN: not llvm-mc -triple=linx64v5 %s 2>&1 | FileCheck %s
# RUN: not clang --target=linx64v5 -c %s -o %t.o 2>&1 | FileCheck %s
B.IOT t#1.last
# CHECK: error:
B.IOT t#1.reuse, last, ->u.reuse<128B>
# CHECK: error:
BSTART.TMOV.UNKNOWN U32
# CHECK: error:
B.IOS ->S0.reuse<128B>
# CHECK: error:
B.IOS S0.reuse<128B>
# CHECK: error:
B.IOS S0.last
# CHECK: error:
B.IOT last, ->t<128KB>
# CHECK: error:
B.IOT t#1.reuse, last, ->t<256KB>
# CHECK: error:
B.IOT t#1.reuse, u#1.reuse, TSize=11, ->t
# CHECK: error:
