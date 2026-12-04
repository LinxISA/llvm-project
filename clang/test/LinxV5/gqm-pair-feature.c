// RUN: %clang -target linx64v5-unknown-linux-musl -Xclang -target-feature -Xclang +gqm-pair -dM -E -x c /dev/null | FileCheck %s --check-prefix=ENABLED
// RUN: %clang -target linx64v5-unknown-linux-musl -dM -E -x c /dev/null | FileCheck %s --check-prefix=DISABLED
// RUN: %clang -target linx64v5-unknown-linux-musl -Xclang -target-feature -Xclang +gqm-pair -Xclang -target-feature -Xclang -gqm-pair -dM -E -x c /dev/null | FileCheck %s --check-prefix=DISABLED
// RUN: %clang -target linx64v5-unknown-linux-musl -Xclang -target-feature -Xclang +gqm-pair -c %s -o %t

// ENABLED: #define __linx_gqm_pair 1
// DISABLED-NOT: __linx_gqm_pair

void compile_gqm_pair(void) {
  __asm__ volatile("C.BSTART.SYS\n"
                   "hl.qinit [a0], a1, ->a2\n"
                   "hl.qpush.inter.rl [a0], a1, a2, ->a3\n"
                   "hl.qpop.inter.aq [a0], ->a3, a1, a2\n"
                   "hl.qrmncnt [a0], ->a3, a1\n"
                   "C.BSTOP\n");
}
