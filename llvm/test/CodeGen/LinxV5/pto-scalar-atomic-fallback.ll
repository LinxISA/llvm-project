; RUN: split-file %s %t
; RUN: not --crash llc -mtriple=linx64v5 -mcpu=janus %t/wide.ll -o /dev/null 2>&1 | FileCheck %s --check-prefix=WIDE
; RUN: not --crash llc -mtriple=linx64v5 -mcpu=janus %t/byte-add.ll -o /dev/null 2>&1 | FileCheck %s --check-prefix=BYTE
; Explicit scoped atomics must diagnose unsupported width/operation selectors.
; WIDE: invalid scoped memory width or scope
; BYTE: invalid scoped atomic operation, order, or width

;--- wide.ll
declare i64 @llvm.linx.scalar.atomic(ptr, i64, i64, i32 immarg, i32 immarg, i32 immarg, i32 immarg)
define i64 @wide_cas(ptr %p, i64 %a, i64 %b) {
  %r = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %a, i64 %b, i32 16, i32 1, i32 4, i32 2)
  ret i64 %r
}
;--- byte-add.ll
declare i64 @llvm.linx.scalar.atomic(ptr, i64, i64, i32 immarg, i32 immarg, i32 immarg, i32 immarg)
define i64 @byte_add(ptr %p, i64 %v) {
  %r = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 1, i32 2, i32 0, i32 0)
  ret i64 %r
}
