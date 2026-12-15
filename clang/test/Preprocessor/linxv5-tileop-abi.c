// RUN: %clang_cc1 -triple linx64v5-unknown-linux-musl -E -dM %s | FileCheck %s
// CHECK-DAG: #define __linx_tileop_abi_min__ 2{{$}}
// CHECK-DAG: #define __linx_tileop_abi_max__ 2{{$}}
