// RUN: %clang_cc1 -triple linx64v5 -E -dM %s | FileCheck %s --check-prefix=DEFAULT
// RUN: %clang_cc1 -triple linx64v5 -target-feature +core4-smt2-placement -E -dM %s | FileCheck %s --check-prefix=CORE4

// DEFAULT-NOT: __linx_core4_smt2__
// CORE4: #define __linx_core4_smt2__ 1
