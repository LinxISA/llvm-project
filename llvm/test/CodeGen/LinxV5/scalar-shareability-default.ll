; RUN: llc -mtriple=linx64v5 -mcpu=janus -verify-machineinstrs -stop-before=linxv5-treg-to-offset < %s -o /dev/null
; RUN: llc -mtriple=linx64v5 -mcpu=janus < %s | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -O0 < %s | FileCheck %s

declare i64 @llvm.linx.scalar.load(ptr, i32 immarg, i32 immarg)
declare void @llvm.linx.scalar.store(ptr, i64, i32 immarg, i32 immarg)
declare i64 @llvm.linx.scalar.atomic(ptr, i64, i64, i32 immarg, i32 immarg, i32 immarg, i32 immarg)

; CHECK-LABEL: shared_scratch:
; CHECK: swi.intra
; CHECK: lwui.intra
define i32 @shared_scratch(ptr %p, i32 %x) {
  %x64 = zext i32 %x to i64
  call void @llvm.linx.scalar.store(ptr %p, i64 %x64, i32 4, i32 1)
  %raw = call i64 @llvm.linx.scalar.load(ptr %p, i32 4, i32 1)
  %v = trunc i64 %raw to i32
  ret i32 %v
}
; CHECK-LABEL: shared_fill:
; CHECK: sbi.intra
; CHECK-NOT: bstart{{.*}}memset
define void @shared_fill(ptr %p, i64 %n) {
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %dst = getelementptr i8, ptr %p, i64 %i
  call void @llvm.linx.scalar.store(ptr %dst, i64 255, i32 1, i32 1)
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}
; CHECK-LABEL: shared_copy:
; CHECK: lbui.intra
; CHECK: sbi.intra
define void @shared_copy(ptr %d, ptr %s, i64 %n) {
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src = getelementptr i8, ptr %s, i64 %i
  %dst = getelementptr i8, ptr %d, i64 %i
  %byte = call i64 @llvm.linx.scalar.load(ptr %src, i32 1, i32 1)
  call void @llvm.linx.scalar.store(ptr %dst, i64 %byte, i32 1, i32 1)
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}
; CHECK-LABEL: shared_atomic:
; CHECK: ld.add.aqrl.inter
define i64 @shared_atomic(ptr %p, i64 %v) {
  %old = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 2, i32 3, i32 0)
  ret i64 %old
}
; CHECK-LABEL: shared_cas:
; CHECK: casd.aqrl.inter
define {i64, i1} @shared_cas(ptr %p, i64 %v, i64 %w) {
  %old = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 %w, i32 8, i32 2, i32 3, i32 2)
  %success = icmp eq i64 %old, %v
  %pair = insertvalue {i64, i1} poison, i64 %old, 0
  %result = insertvalue {i64, i1} %pair, i1 %success, 1
  ret {i64, i1} %result
}
; CHECK-LABEL: inter_vector:
; CHECK: sdi.inter
; CHECK: sdi.inter
; CHECK: ldi.inter
; CHECK: ldi.inter
define <2 x i64> @inter_vector(ptr %p, <2 x i64> %v) {
  %a = extractelement <2 x i64> %v, i32 0
  %b = extractelement <2 x i64> %v, i32 1
  %q = getelementptr i64, ptr %p, i64 1
  call void @llvm.linx.scalar.store(ptr %p, i64 %a, i32 8, i32 2)
  call void @llvm.linx.scalar.store(ptr %q, i64 %b, i32 8, i32 2)
  %x = call i64 @llvm.linx.scalar.load(ptr %p, i32 8, i32 2)
  %y = call i64 @llvm.linx.scalar.load(ptr %q, i32 8, i32 2)
  %first = insertelement <2 x i64> poison, i64 %x, i32 0
  %r = insertelement <2 x i64> %first, i64 %y, i32 1
  ret <2 x i64> %r
}
; CHECK-LABEL: ordered_load_store:
; CHECK: swapd.rl.inter
; CHECK: lr.d.aq.inter
define i64 @ordered_load_store(ptr %p, i64 %v) {
  %old = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 2, i32 1, i32 1)
  %r = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 8, i32 2, i32 2, i32 3)
  ret i64 %r
}
; Private remains available as an explicit per-access selector.
; CHECK-LABEL: explicit_private:
; CHECK: lwui.private
define i64 @explicit_private(ptr %p) {
  %r = call i64 @llvm.linx.scalar.load(ptr %p, i32 4, i32 0)
  ret i64 %r
}

; Ordinary atomics retain their memory order and use the Private default.
; CHECK-LABEL: private_atomic:
; CHECK-NOT: .intra
; CHECK-NOT: .inter
; CHECK: ld.add.aqrl
; CHECK: c.setc.tgt
define i64 @private_atomic(ptr %p, i64 %v) {
  %old = atomicrmw add ptr %p, i64 %v acq_rel
  ret i64 %old
}
; CHECK-LABEL: private_volatile:
; CHECK-NOT: .intra
; CHECK-NOT: .inter
; CHECK: sw
; CHECK: lw
; CHECK: c.setc.tgt
define i32 @private_volatile(ptr %p, i32 %v) {
  store volatile i32 %v, ptr %p, align 4
  %r = load volatile i32, ptr %p, align 4
  ret i32 %r
}
