// RUN: not llvm-mc -triple=linx64v5 -filetype=obj %s -o /dev/null 2>&1 | FileCheck %s

B.VIEW Src2, [:, :]
B.VIEW Src0, [t, a1:]
B.VIEW Src1, [a2:, 9]
B.VIEW Dst, [:, :].T
B.VIEW Dst, [:, :], INIT, INIT
B.VIEW Src1, [:, :], LAST

// CHECK: error: expected Src0, Src1 or Dst
// CHECK-COUNT-2: error: B.VIEW requires an absolute GPR or ':'
// CHECK: error: invalid B.VIEW modifier
// CHECK: error: expected a distinct INIT or LAST
// CHECK: error: invalid B.VIEW modifier
