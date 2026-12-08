; RUN: opt -mtriple=linx64v5 -passes='default<O0>' -S %s | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -filetype=obj %s -o %t.o
declare void @llvm.va_copy(ptr, ptr)
define void @copy(ptr %destination, ptr %source) {
  call void @llvm.va_copy(ptr %destination, ptr %source)
  ret void
}
; CHECK-LABEL: define void @copy
; Ordinary va_list copies keep standard LLVM semantics.
; CHECK-NOT: @llvm.linx.scalar
; CHECK: call void @llvm.va_copy
; CHECK: ret void
