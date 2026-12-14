// RUN: %clang++ --target=linx64v5 -mcpu=janus -Xclang -target-feature -Xclang +core4-smt2-placement -O2 -c %s -o %t.o
// RUN: llvm-objdump -d --mattr=+core4-smt2-placement --no-show-raw-insn %t.o | FileCheck %s

void tile_add() {
  asm volatile("TADD <Row=32, Col=1, FP32, PEMask=5>, T#1, T#1, ->T<128B>");
}

void shared_move() {
  asm volatile("BSTART.TMOV FP32\n"
               "B.IOT t#1, mask=0101, last\n"
               "B.IOS mask=0101, ->S0<128B>\n");
}

// CHECK-LABEL: <_Z8tile_addv>:
// CHECK: BSTART.TEPL TADD, FP32
// CHECK-NEXT: B.MASK 5
// CHECK: B.IOT t#1, t#1, mask=1111, last, ->t<128B>
// CHECK-LABEL: <_Z11shared_movev>:
// CHECK: BSTART.TMOV FP32
// CHECK-NEXT: B.MASK 5
// CHECK: B.IOT t#1, mask=1111, last
// CHECK: B.IOS mask=1111, ->S0<128B>
