; RUN: llc -mtriple=linx64v5 -mcpu=janus -stop-after=finalize-isel -verify-machineinstrs < %s | FileCheck %s
; Check explicit scoped widths/order, and a library-style CAS success compares
; only memory bits even when the native old-value extension differs by width.
target triple = "linx64v5"

declare i64 @llvm.linx.scalar.atomic(ptr, i64, i64, i32 immarg, i32 immarg, i32 immarg, i32 immarg)

; CHECK-LABEL: name: byte_success
; CHECK: %{{[0-9]+}}:gr = BIC %{{[0-9]+}}, 8, 56
; CHECK: %{{[0-9]+}}:gr = BIC %{{[0-9]+}}, 8, 56
; CHECK: %[[OLD:[0-9]+]]:gr = CG_SCOPED_CASB_AQ_1 %{{[0-9]+}}, %[[EXPECTED:[0-9]+]],
; CHECK-SAME: volatile load store acquire acquire (s8)
; CHECK: %[[MASK:[0-9]+]]:mixedgpr = BIC %[[OLD]], 8, 56
; CHECK: CMP_EQ killed %[[MASK]], %[[EXPECTED]]
define {i8, i1} @byte_success(ptr %p, i8 %expected, i8 %desired) {
  %e = zext i8 %expected to i64
  %d = zext i8 %desired to i64
  %raw = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %e, i64 %d, i32 1, i32 1, i32 2, i32 2)
  %old = trunc i64 %raw to i8
  %success = icmp eq i8 %old, %expected
  %pair = insertvalue {i8, i1} poison, i8 %old, 0
  %r = insertvalue {i8, i1} %pair, i1 %success, 1
  ret {i8, i1} %r
}

; CHECK-LABEL: name: word_success
; CHECK: %[[OLDW:[0-9]+]]:gr = CG_SCOPED_CASW_AQRL_1
; CHECK-SAME: volatile load store acq_rel acquire (s32)
; CHECK: %[[MASKW:[0-9]+]]:mixedgpr = OR_SW $r0, %[[OLDW]], 0
; CHECK: CMP_EQ_SW killed %[[MASKW]],
define {i32, i1} @word_success(ptr %p, i32 %expected, i32 %desired) {
  %e = zext i32 %expected to i64
  %d = zext i32 %desired to i64
  %raw = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %e, i64 %d, i32 4, i32 1, i32 3, i32 2)
  %old = trunc i64 %raw to i32
  %success = icmp eq i32 %old, %expected
  %pair = insertvalue {i32, i1} poison, i32 %old, 0
  %r = insertvalue {i32, i1} %pair, i1 %success, 1
  ret {i32, i1} %r
}

; CHECK-LABEL: name: sc_cas
; CHECK: FENCE_D 3, 3
; CHECK: CG_SCOPED_CASD_AQRL_1
; CHECK-SAME: volatile load store seq_cst seq_cst (s64)
; CHECK: FENCE_D 3, 3
define i64 @sc_cas(ptr %p, i64 %expected, i64 %desired) {
  %old = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 4, i32 2)
  ret i64 %old
}

; CHECK-LABEL: name: ordered_store
; CHECK: CG_SCOPED_SWAPD_RL_1
; CHECK-SAME: :: (volatile load store release (s64)
; CHECK: PseudoRET
define void @ordered_store(ptr %p, i64 %v) {
  %old = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 1)
  ret void
}
