// RUN: llvm-mc %s --triple=linx64v5 --show-encoding | FileCheck %s

// A source-only Local binding retains the source without any PE selector.
B.IOT t#1.reuse
// CHECK: B.IOT t#1.reuse
// CHECK-SAME: encoding: [0x13,0x50,0x00,0x00]
