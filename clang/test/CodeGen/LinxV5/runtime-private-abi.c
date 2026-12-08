// RUN: not %clang --target=linx64v5 -mlinx-runtime-intra-abi -fsyntax-only %s 2>&1 | FileCheck %s --check-prefix=REMOVED
// RUN: not %clang_cc1 -triple linx64v5 -mlinx-runtime-intra-abi -fsyntax-only %s 2>&1 | FileCheck %s --check-prefix=REMOVED
// RUN: %clang_cc1 -triple linx64v5 -emit-llvm -o - %s | FileCheck %s
// RUN: %clang_cc1 -triple linx64v5 -O2 -emit-obj -o %t.o %s
// RUN: %clang --target=linx64v5 -mcpu=janus -O2 -c %s -o %t.driver.o
// REMOVED: unknown argument: '-mlinx-runtime-intra-abi'

// Ordinary external and indirect calls use the Private ABI.
extern void external(int *);
void invoke(void (*constructor)(void), int *p) {
  constructor();
  external(p);
}
// CHECK: call void %{{.*}}()
// CHECK: call void @external(ptr {{.*}})
// CHECK-NOT: "linx-scalar-shareability"="intra"
// CHECK-NOT: "linx-runtime-intra-abi"
