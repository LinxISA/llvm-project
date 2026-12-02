// RUN: %clang -target linx64v5-unknown-linux-musl -O0 -fno-function-sections -c %s -o %t.o0.o
// RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.o0.o | FileCheck %s --check-prefix=DIS
// RUN: %clang -target linx64v5-unknown-linux-musl -O2 -mno-relax -fno-function-sections -mllvm -linxv5-enable-generic-element=true -c %s -o %t.direct.o
// RUN: %clang -target linx64v5-unknown-linux-musl -O2 -mno-relax -fno-function-sections -mllvm -linxv5-enable-generic-element=true -S %s -o %t.s
// RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.s -o %t.roundtrip.o
// RUN: llvm-objcopy --dump-section=.text=%t.direct.text %t.direct.o
// RUN: llvm-objcopy --dump-section=.text=%t.roundtrip.text %t.roundtrip.o
// RUN: cmp %t.direct.text %t.roundtrip.text
// RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.direct.o | FileCheck %s --check-prefix=DIS
//
// Ordinary template parameters select the final ISA mask across two helper
// calls, at O0 as well as O2. The leaf retains both explicit masks.

template <unsigned PE_MASK>
__attribute__((noinline)) static void operation() {
  static_assert(PE_MASK == 8 || PE_MASK == 15);
  asm volatile(
      "BSTART.TEPL TADD, U32\n"
      ".if %c0 == 8\n"
      "B.IOT mask=1000, last, ->t<128B>\n"
      ".else\n"
      "B.IOT mask=1111, last, ->t<128B>\n"
      ".endif\n"
      "BSTOP\n" : : "i"(PE_MASK));
}

template <unsigned PE_MASK>
__attribute__((noinline)) static void stage() {
  operation<PE_MASK>();
}

// DIS-LABEL: <pe0>:
extern "C" void pe0() { stage<8>(); }
// DIS-LABEL: <all_pes>:
extern "C" void all_pes() { stage<15>(); }

// DIS-LABEL: <_ZL9operationILj8EEvv>:
// DIS: B.IOT mask=1000, last, ->t<128B>
// DIS-LABEL: <_ZL9operationILj15EEvv>:
// DIS: B.IOT mask=1111, last, ->t<128B>
