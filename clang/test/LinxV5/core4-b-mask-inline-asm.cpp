// RUN: %clang++ --target=linx64v5 -mcpu=janus -O2 -c %s -o %t.o
// RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t.o | FileCheck %s

template <unsigned Mask> __attribute__((always_inline)) inline void placement() {
  asm volatile("B.MASK %c0" : : "i"(Mask));
}

template <unsigned Mask>
__attribute__((always_inline)) inline void broadcast() {
  asm volatile("B.MASK %c0, BCAST" : : "i"(Mask));
}

void two_pe() { placement<10>(); }
// CHECK-LABEL: <_Z6two_pev>:
// CHECK: B.MASK 10

void four_pe_broadcast() { broadcast<15>(); }
// CHECK-LABEL: <_Z17four_pe_broadcastv>:
// CHECK: B.MASK 15, BCAST
