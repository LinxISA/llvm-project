; RUN: llc -mtriple=linx64v5 -enable-all-vector-as-tilereg=true -filetype=obj %s -o %t.direct.o
; RUN: llc -mtriple=linx64v5 -enable-all-vector-as-tilereg=true %s -o %t.s
; RUN: FileCheck %s < %t.s
; RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.s -o %t.replay.o
; RUN: llvm-objcopy --dump-section=.text=%t.direct %t.direct.o
; RUN: llvm-objcopy --dump-section=.text=%t.replay %t.replay.o
; RUN: cmp %t.direct %t.replay
;
; The dotted TLSU forms emitted by llc must replay the same DIM and binder
; command order as the direct object emitter.
; CHECK-LABEL: transfer:
; CHECK: TLOAD.ND2M32
; CHECK: TSTORE.M322ND
define void @transfer(ptr %src, ptr %dst) {
  %tile = call <128 x i32> @llvm.linx.blk.tload.v128i32(i64 4, i64 32, i64 1, i64 1, i64 0, i64 21, ptr %src, i64 16)
  call void @llvm.linx.blk.tstore.v128i32(i64 4, i64 32, i64 1, i64 1, i64 24, ptr %dst, i64 16, <128 x i32> %tile)
  ret void
}

declare <128 x i32> @llvm.linx.blk.tload.v128i32(i64, i64, i64, i64, i64, i64, ptr, i64)
declare void @llvm.linx.blk.tstore.v128i32(i64, i64, i64, i64, i64, ptr, i64, <128 x i32>)
