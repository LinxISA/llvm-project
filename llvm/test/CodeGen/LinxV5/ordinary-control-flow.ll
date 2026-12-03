; RUN: llc -mtriple=linx64v5 -mcpu=janus -O0 %s -o - | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -O2 %s -o - | FileCheck %s
; RUN: opt -mtriple=linx64v5 -passes='default<O2>' -S %s | FileCheck %s --check-prefix=IR
;
; Ordinary scalar control flow needs no element language mode or region marker.
; CHECK-LABEL: ordinary_condition:
; CHECK: BSTART.STD RET
; IR-LABEL: define i32 @ordinary_condition(
; IR-NOT: llvm.linx.experimental.element
; IR-NOT: linx.elementwise
; IR: ret i32

define i32 @ordinary_condition(i32 %x, i32 %y) {
entry:
  %cond = icmp ult i32 %x, %y
  br i1 %cond, label %then, label %else
then:
  ret i32 %x
else:
  ret i32 %y
}
