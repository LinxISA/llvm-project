// RUN: %clang --target=linx64v5 -x assembler -c %S/../../../llvm/test/MC/LinxV5/gqm-ld-st.s -o %t.o
// RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %S/../../../llvm/test/MC/LinxV5/gqm-ld-st.s --check-prefix=DIS

// The source and checks live with the MC tests.  This file ensures Clang's
// integrated assembler accepts the same canonical GQM range syntax.
