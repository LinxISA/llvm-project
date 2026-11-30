; RUN: llc -mtriple=linx64v5 -enable-all-vector-as-tilereg=true -filetype=obj %s -o %t.o
; RUN: llvm-objdump -d --no-show-raw-insn -M no-tile-macros %t.o | FileCheck %s --implicit-check-not=65536
;
; Optional execution check (independent row patterns and adjacent canaries):
; python3 Inputs/vector-memory-64k-runtime.py <LLVM_BIN> <GFRUN>

target triple = "linx64v5-unknown-linux-musl"

; A single row still fits. The assembler omits LB1=1 and the zero stride.
; CHECK-LABEL: <copy_u8_32k>:
; CHECK: BSTART.TLOAD{{[ \t]+}}U8
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb0
; CHECK-NOT: ->lb1
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb2
; CHECK: B.IOT{{.*}}<32KB>
; CHECK: B.IOR{{[ \t]+}}[a0], []
; CHECK: BSTART.TSTORE{{[ \t]+}}U8
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb0
; CHECK-NOT: ->lb1
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb2
; CHECK: B.IOR{{[ \t]+}}[a1], []
define void @copy_u8_32k(ptr %src, ptr %dst) {
  %v = load volatile <32768 x i8>, ptr %src, align 32
  store volatile <32768 x i8> %v, ptr %dst, align 32
  ret void
}

; 1 x 65536 wraps LB0/LB2 to zero during execution. Both operations must
; address the second row using source operand 1 as its byte stride.
; CHECK-LABEL: <copy_u8_64k>:
; CHECK: lui{{[ \t]+}}8,{{.*}}->[[PITCH:[a-z][a-z0-9]*]]
; CHECK: BSTART.TLOAD{{[ \t]+}}U8
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb0
; CHECK: {{(B.DIM|C.B.DIMI)}}{{.*}}2,{{.*}}->lb1
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb2
; CHECK: B.IOT{{.*}}<64KB>
; CHECK: B.IOR{{[ \t]+}}[a0, [[PITCH]]], []
; CHECK: BSTART.TSTORE{{[ \t]+}}U8
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb0
; CHECK: {{(B.DIM|C.B.DIMI)}}{{.*}}2,{{.*}}->lb1
; CHECK: B.DIM{{.*}}32768,{{.*}}->lb2
; CHECK: B.IOR{{[ \t]+}}[a1, [[PITCH]]], []
define void @copy_u8_64k(ptr %src, ptr %dst) {
  %v = load volatile <65536 x i8>, ptr %src, align 32
  store volatile <65536 x i8> %v, ptr %dst, align 32
  ret void
}
