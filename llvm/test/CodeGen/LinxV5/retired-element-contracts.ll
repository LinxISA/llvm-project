; RUN: split-file %s %t
; RUN: not llc -mtriple=linx64v5 -O0 %t/attr.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/attr.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/attr.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/attr.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/loop.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/loop.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/loop.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/loop.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/instruction.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/instruction.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/instruction.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/instruction.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/sentinel.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/sentinel.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/sentinel.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/sentinel.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/view.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/view.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/view.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/view.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/mask.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/mask.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/mask.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/mask.ll -disable-output 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O0 %t/old-add.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not llc -mtriple=linx64v5 -O2 %t/old-add.ll -o /dev/null 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O0>' %t/old-add.ll -disable-output 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes='default<O2>' %t/old-add.ll -disable-output 2>&1 | FileCheck %s
; CHECK: Linx element-for/element-if IR has been removed

;--- attr.ll
define void @old() "linx.elementwise" { ret void }
;--- loop.ll
define void @old() {
  br label %loop
loop:
  br i1 false, label %loop, label %exit, !llvm.loop !0
exit:
  ret void
}
!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.linx.pto.element.region", !2}
!2 = distinct !{}
;--- instruction.ll
define void @old() {
  ret void, !linx.pto.element.vp.owner !0
}
!0 = distinct !{}
;--- sentinel.ll
declare void @llvm.linx.experimental.element.region(metadata)
define void @old() {
  call void @llvm.linx.experimental.element.region(metadata !0)
  ret void
}
!0 = distinct !{}
;--- view.ll
@annotation = private constant [18 x i8] c"pto.element.view:\00"
declare ptr @llvm.ptr.annotation.p0.p0(ptr, ptr, ptr, i32, ptr)
define void @old(ptr %p) {
  %v = call ptr @llvm.ptr.annotation.p0.p0(ptr %p, ptr @annotation, ptr null, i32 0, ptr null)
  ret void
}
;--- mask.ll
declare <32 x i1> @llvm.linx.experimental.ew.mask.splat.v32i1(i1)
define void @old() {
  %v = call <32 x i1> @llvm.linx.experimental.ew.mask.splat.v32i1(i1 true)
  ret void
}

;--- old-add.ll
declare <32 x i32> @llvm.linx.experimental.ew.tadd.masked.v32i32.v32i32.v32i32.v32i32(i64, i64, i64, i64, <32 x i32>, <32 x i32>, <32 x i32>, i64, i64)
define void @old(<32 x i32> %v, <32 x i32> %mask) {
  %r = call <32 x i32> @llvm.linx.experimental.ew.tadd.masked.v32i32.v32i32.v32i32.v32i32(i64 1, i64 32, i64 25, i64 0, <32 x i32> %v, <32 x i32> %v, <32 x i32> %mask, i64 0, i64 1)
  ret void
}
