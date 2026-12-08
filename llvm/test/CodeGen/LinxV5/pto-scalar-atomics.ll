; RUN: llc -mtriple=linx64v5 -mcpu=janus -linxv5-enable-clock-hand-opt=false < %s | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus < %s | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -verify-machineinstrs -stop-after=finalize-isel < %s -o /dev/null
; RUN: llc -mtriple=linx64v5 -mcpu=janus -linxv5-enable-clock-hand-opt=false -filetype=obj < %s -o %t.o
; Native PTO atomics must never silently lower to atomic library calls.
; CHECK-NOT: __atomic
target triple = "linx64v5"

; CHECK-LABEL: cas_8_monotonic:
; CHECK: casb
define { i8, i1 } @cas_8_monotonic(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 0, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  ret { i8, i1 } %7
}

; CHECK-LABEL: swap_8_monotonic:
; CHECK: swapb
define i8 @swap_8_monotonic(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 0, i32 1)
  %3 = trunc i64 %2 to i8
  ret i8 %3
}

; CHECK-LABEL: cas_8_acquire:
; CHECK: casb.aq
define { i8, i1 } @cas_8_acquire(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 2, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  ret { i8, i1 } %7
}

; CHECK-LABEL: swap_8_acquire:
; CHECK: swapb.aq
define i8 @swap_8_acquire(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 2, i32 1)
  %3 = trunc i64 %2 to i8
  ret i8 %3
}

; CHECK-LABEL: cas_8_release:
; CHECK: casb.rl
define { i8, i1 } @cas_8_release(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 1, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  ret { i8, i1 } %7
}

; CHECK-LABEL: swap_8_release:
; CHECK: swapb.rl
define i8 @swap_8_release(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  ret i8 %3
}

; CHECK-LABEL: cas_8_acq_rel:
; CHECK: casb.aqrl
define { i8, i1 } @cas_8_acq_rel(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 3, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  ret { i8, i1 } %7
}

; CHECK-LABEL: swap_8_acq_rel:
; CHECK: swapb.aqrl
define i8 @swap_8_acq_rel(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 3, i32 1)
  %3 = trunc i64 %2 to i8
  ret i8 %3
}

; CHECK-LABEL: cas_8_seq_cst:
; CHECK: casb.aqrl
define { i8, i1 } @cas_8_seq_cst(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 4, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  ret { i8, i1 } %7
}

; CHECK-LABEL: swap_8_seq_cst:
; CHECK: swapb.aqrl
define i8 @swap_8_seq_cst(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 4, i32 1)
  %3 = trunc i64 %2 to i8
  ret i8 %3
}

; CHECK-LABEL: cas_16_monotonic:
; CHECK: cash
define { i16, i1 } @cas_16_monotonic(ptr %p, i16 %expected, i16 %desired) {
  %1 = zext i16 %expected to i64
  %2 = zext i16 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 2, i32 1, i32 0, i32 2)
  %4 = trunc i64 %3 to i16
  %5 = insertvalue { i16, i1 } undef, i16 %4, 0
  %6 = icmp eq i16 %4, %expected
  %7 = insertvalue { i16, i1 } %5, i1 %6, 1
  ret { i16, i1 } %7
}

; CHECK-LABEL: swap_16_monotonic:
; CHECK: swaph
define i16 @swap_16_monotonic(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 0, i32 1)
  %3 = trunc i64 %2 to i16
  ret i16 %3
}

; CHECK-LABEL: cas_16_acquire:
; CHECK: cash.aq
define { i16, i1 } @cas_16_acquire(ptr %p, i16 %expected, i16 %desired) {
  %1 = zext i16 %expected to i64
  %2 = zext i16 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 2, i32 1, i32 2, i32 2)
  %4 = trunc i64 %3 to i16
  %5 = insertvalue { i16, i1 } undef, i16 %4, 0
  %6 = icmp eq i16 %4, %expected
  %7 = insertvalue { i16, i1 } %5, i1 %6, 1
  ret { i16, i1 } %7
}

; CHECK-LABEL: swap_16_acquire:
; CHECK: swaph.aq
define i16 @swap_16_acquire(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  ret i16 %3
}

; CHECK-LABEL: cas_16_release:
; CHECK: cash.rl
define { i16, i1 } @cas_16_release(ptr %p, i16 %expected, i16 %desired) {
  %1 = zext i16 %expected to i64
  %2 = zext i16 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 2, i32 1, i32 1, i32 2)
  %4 = trunc i64 %3 to i16
  %5 = insertvalue { i16, i1 } undef, i16 %4, 0
  %6 = icmp eq i16 %4, %expected
  %7 = insertvalue { i16, i1 } %5, i1 %6, 1
  ret { i16, i1 } %7
}

; CHECK-LABEL: swap_16_release:
; CHECK: swaph.rl
define i16 @swap_16_release(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 1, i32 1)
  %3 = trunc i64 %2 to i16
  ret i16 %3
}

; CHECK-LABEL: cas_16_acq_rel:
; CHECK: cash.aqrl
define { i16, i1 } @cas_16_acq_rel(ptr %p, i16 %expected, i16 %desired) {
  %1 = zext i16 %expected to i64
  %2 = zext i16 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 2, i32 1, i32 3, i32 2)
  %4 = trunc i64 %3 to i16
  %5 = insertvalue { i16, i1 } undef, i16 %4, 0
  %6 = icmp eq i16 %4, %expected
  %7 = insertvalue { i16, i1 } %5, i1 %6, 1
  ret { i16, i1 } %7
}

; CHECK-LABEL: swap_16_acq_rel:
; CHECK: swaph.aqrl
define i16 @swap_16_acq_rel(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 3, i32 1)
  %3 = trunc i64 %2 to i16
  ret i16 %3
}

; CHECK-LABEL: cas_16_seq_cst:
; CHECK: cash.aqrl
define { i16, i1 } @cas_16_seq_cst(ptr %p, i16 %expected, i16 %desired) {
  %1 = zext i16 %expected to i64
  %2 = zext i16 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 2, i32 1, i32 4, i32 2)
  %4 = trunc i64 %3 to i16
  %5 = insertvalue { i16, i1 } undef, i16 %4, 0
  %6 = icmp eq i16 %4, %expected
  %7 = insertvalue { i16, i1 } %5, i1 %6, 1
  ret { i16, i1 } %7
}

; CHECK-LABEL: swap_16_seq_cst:
; CHECK: swaph.aqrl
define i16 @swap_16_seq_cst(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 4, i32 1)
  %3 = trunc i64 %2 to i16
  ret i16 %3
}

; CHECK-LABEL: cas_32_monotonic:
; CHECK: casw
define { i32, i1 } @cas_32_monotonic(ptr %p, i32 %expected, i32 %desired) {
  %1 = zext i32 %expected to i64
  %2 = zext i32 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 4, i32 1, i32 0, i32 2)
  %4 = trunc i64 %3 to i32
  %5 = insertvalue { i32, i1 } undef, i32 %4, 0
  %6 = icmp eq i32 %4, %expected
  %7 = insertvalue { i32, i1 } %5, i1 %6, 1
  ret { i32, i1 } %7
}

; CHECK-LABEL: swap_32_monotonic:
; CHECK: swapw
define i32 @swap_32_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 1)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: cas_32_acquire:
; CHECK: casw.aq
define { i32, i1 } @cas_32_acquire(ptr %p, i32 %expected, i32 %desired) {
  %1 = zext i32 %expected to i64
  %2 = zext i32 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 4, i32 1, i32 2, i32 2)
  %4 = trunc i64 %3 to i32
  %5 = insertvalue { i32, i1 } undef, i32 %4, 0
  %6 = icmp eq i32 %4, %expected
  %7 = insertvalue { i32, i1 } %5, i1 %6, 1
  ret { i32, i1 } %7
}

; CHECK-LABEL: swap_32_acquire:
; CHECK: swapw.aq
define i32 @swap_32_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 1)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: cas_32_release:
; CHECK: casw.rl
define { i32, i1 } @cas_32_release(ptr %p, i32 %expected, i32 %desired) {
  %1 = zext i32 %expected to i64
  %2 = zext i32 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 4, i32 1, i32 1, i32 2)
  %4 = trunc i64 %3 to i32
  %5 = insertvalue { i32, i1 } undef, i32 %4, 0
  %6 = icmp eq i32 %4, %expected
  %7 = insertvalue { i32, i1 } %5, i1 %6, 1
  ret { i32, i1 } %7
}

; CHECK-LABEL: swap_32_release:
; CHECK: swapw.rl
define i32 @swap_32_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 1)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: cas_32_acq_rel:
; CHECK: casw.aqrl
define { i32, i1 } @cas_32_acq_rel(ptr %p, i32 %expected, i32 %desired) {
  %1 = zext i32 %expected to i64
  %2 = zext i32 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 4, i32 1, i32 3, i32 2)
  %4 = trunc i64 %3 to i32
  %5 = insertvalue { i32, i1 } undef, i32 %4, 0
  %6 = icmp eq i32 %4, %expected
  %7 = insertvalue { i32, i1 } %5, i1 %6, 1
  ret { i32, i1 } %7
}

; CHECK-LABEL: swap_32_acq_rel:
; CHECK: swapw.aqrl
define i32 @swap_32_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 1)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: cas_32_seq_cst:
; CHECK: casw.aqrl
define { i32, i1 } @cas_32_seq_cst(ptr %p, i32 %expected, i32 %desired) {
  %1 = zext i32 %expected to i64
  %2 = zext i32 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 4, i32 1, i32 4, i32 2)
  %4 = trunc i64 %3 to i32
  %5 = insertvalue { i32, i1 } undef, i32 %4, 0
  %6 = icmp eq i32 %4, %expected
  %7 = insertvalue { i32, i1 } %5, i1 %6, 1
  ret { i32, i1 } %7
}

; CHECK-LABEL: swap_32_seq_cst:
; CHECK: swapw.aqrl
define i32 @swap_32_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 1)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: cas_64_monotonic:
; CHECK: casd
define { i64, i1 } @cas_64_monotonic(ptr %p, i64 %expected, i64 %desired) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 0, i32 2)
  %2 = insertvalue { i64, i1 } undef, i64 %1, 0
  %3 = icmp eq i64 %1, %expected
  %4 = insertvalue { i64, i1 } %2, i1 %3, 1
  ret { i64, i1 } %4
}

; CHECK-LABEL: swap_64_monotonic:
; CHECK: swapd
define i64 @swap_64_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 1)
  ret i64 %1
}

; CHECK-LABEL: cas_64_acquire:
; CHECK: casd.aq
define { i64, i1 } @cas_64_acquire(ptr %p, i64 %expected, i64 %desired) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 2, i32 2)
  %2 = insertvalue { i64, i1 } undef, i64 %1, 0
  %3 = icmp eq i64 %1, %expected
  %4 = insertvalue { i64, i1 } %2, i1 %3, 1
  ret { i64, i1 } %4
}

; CHECK-LABEL: swap_64_acquire:
; CHECK: swapd.aq
define i64 @swap_64_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 1)
  ret i64 %1
}

; CHECK-LABEL: cas_64_release:
; CHECK: casd.rl
define { i64, i1 } @cas_64_release(ptr %p, i64 %expected, i64 %desired) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 1, i32 2)
  %2 = insertvalue { i64, i1 } undef, i64 %1, 0
  %3 = icmp eq i64 %1, %expected
  %4 = insertvalue { i64, i1 } %2, i1 %3, 1
  ret { i64, i1 } %4
}

; CHECK-LABEL: swap_64_release:
; CHECK: swapd.rl
define i64 @swap_64_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 1)
  ret i64 %1
}

; CHECK-LABEL: cas_64_acq_rel:
; CHECK: casd.aqrl
define { i64, i1 } @cas_64_acq_rel(ptr %p, i64 %expected, i64 %desired) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 3, i32 2)
  %2 = insertvalue { i64, i1 } undef, i64 %1, 0
  %3 = icmp eq i64 %1, %expected
  %4 = insertvalue { i64, i1 } %2, i1 %3, 1
  ret { i64, i1 } %4
}

; CHECK-LABEL: swap_64_acq_rel:
; CHECK: swapd.aqrl
define i64 @swap_64_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 1)
  ret i64 %1
}

; CHECK-LABEL: cas_64_seq_cst:
; CHECK: casd.aqrl
define { i64, i1 } @cas_64_seq_cst(ptr %p, i64 %expected, i64 %desired) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %expected, i64 %desired, i32 8, i32 1, i32 4, i32 2)
  %2 = insertvalue { i64, i1 } undef, i64 %1, 0
  %3 = icmp eq i64 %1, %expected
  %4 = insertvalue { i64, i1 } %2, i1 %3, 1
  ret { i64, i1 } %4
}

; CHECK-LABEL: swap_64_seq_cst:
; CHECK: swapd.aqrl
define i64 @swap_64_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 1)
  ret i64 %1
}

; CHECK-LABEL: rmw_32_add_monotonic:
; CHECK: lw.add
define i32 @rmw_32_add_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 0)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_add_acquire:
; CHECK: lw.add.aq
define i32 @rmw_32_add_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 0)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_add_release:
; CHECK: lw.add.rl
define i32 @rmw_32_add_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 0)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_add_acq_rel:
; CHECK: lw.add.aqrl
define i32 @rmw_32_add_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 0)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_add_seq_cst:
; CHECK: lw.add.aqrl
define i32 @rmw_32_add_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 0)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_sub_monotonic:
; CHECK: lw.add
define i32 @rmw_32_sub_monotonic(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 0, i32 0)
  %4 = trunc i64 %3 to i32
  ret i32 %4
}

; CHECK-LABEL: rmw_32_sub_acquire:
; CHECK: lw.add.aq
define i32 @rmw_32_sub_acquire(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 2, i32 0)
  %4 = trunc i64 %3 to i32
  ret i32 %4
}

; CHECK-LABEL: rmw_32_sub_release:
; CHECK: lw.add.rl
define i32 @rmw_32_sub_release(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 1, i32 0)
  %4 = trunc i64 %3 to i32
  ret i32 %4
}

; CHECK-LABEL: rmw_32_sub_acq_rel:
; CHECK: lw.add.aqrl
define i32 @rmw_32_sub_acq_rel(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 3, i32 0)
  %4 = trunc i64 %3 to i32
  ret i32 %4
}

; CHECK-LABEL: rmw_32_sub_seq_cst:
; CHECK: lw.add.aqrl
define i32 @rmw_32_sub_seq_cst(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 4, i32 0)
  %4 = trunc i64 %3 to i32
  ret i32 %4
}

; CHECK-LABEL: rmw_32_and_monotonic:
; CHECK: lw.and
define i32 @rmw_32_and_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 5)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_and_acquire:
; CHECK: lw.and.aq
define i32 @rmw_32_and_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 5)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_and_release:
; CHECK: lw.and.rl
define i32 @rmw_32_and_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 5)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_and_acq_rel:
; CHECK: lw.and.aqrl
define i32 @rmw_32_and_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 5)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_and_seq_cst:
; CHECK: lw.and.aqrl
define i32 @rmw_32_and_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 5)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_or_monotonic:
; CHECK: lw.or
define i32 @rmw_32_or_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 6)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_or_acquire:
; CHECK: lw.or.aq
define i32 @rmw_32_or_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 6)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_or_release:
; CHECK: lw.or.rl
define i32 @rmw_32_or_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 6)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_or_acq_rel:
; CHECK: lw.or.aqrl
define i32 @rmw_32_or_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 6)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_or_seq_cst:
; CHECK: lw.or.aqrl
define i32 @rmw_32_or_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 6)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_xor_monotonic:
; CHECK: lw.xor
define i32 @rmw_32_xor_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 7)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_xor_acquire:
; CHECK: lw.xor.aq
define i32 @rmw_32_xor_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 7)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_xor_release:
; CHECK: lw.xor.rl
define i32 @rmw_32_xor_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 7)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_xor_acq_rel:
; CHECK: lw.xor.aqrl
define i32 @rmw_32_xor_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 7)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_xor_seq_cst:
; CHECK: lw.xor.aqrl
define i32 @rmw_32_xor_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 7)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_max_monotonic:
; CHECK: lw.smax
define i32 @rmw_32_max_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 9)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_max_acquire:
; CHECK: lw.smax.aq
define i32 @rmw_32_max_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 9)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_max_release:
; CHECK: lw.smax.rl
define i32 @rmw_32_max_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 9)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_max_acq_rel:
; CHECK: lw.smax.aqrl
define i32 @rmw_32_max_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 9)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_max_seq_cst:
; CHECK: lw.smax.aqrl
define i32 @rmw_32_max_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 9)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_min_monotonic:
; CHECK: lw.smin
define i32 @rmw_32_min_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 8)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_min_acquire:
; CHECK: lw.smin.aq
define i32 @rmw_32_min_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 8)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_min_release:
; CHECK: lw.smin.rl
define i32 @rmw_32_min_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 8)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_min_acq_rel:
; CHECK: lw.smin.aqrl
define i32 @rmw_32_min_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 8)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_min_seq_cst:
; CHECK: lw.smin.aqrl
define i32 @rmw_32_min_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 8)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umax_monotonic:
; CHECK: lw.umax
define i32 @rmw_32_umax_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 11)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umax_acquire:
; CHECK: lw.umax.aq
define i32 @rmw_32_umax_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 11)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umax_release:
; CHECK: lw.umax.rl
define i32 @rmw_32_umax_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 11)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umax_acq_rel:
; CHECK: lw.umax.aqrl
define i32 @rmw_32_umax_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 11)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umax_seq_cst:
; CHECK: lw.umax.aqrl
define i32 @rmw_32_umax_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 11)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umin_monotonic:
; CHECK: lw.umin
define i32 @rmw_32_umin_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 10)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umin_acquire:
; CHECK: lw.umin.aq
define i32 @rmw_32_umin_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 10)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umin_release:
; CHECK: lw.umin.rl
define i32 @rmw_32_umin_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 10)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umin_acq_rel:
; CHECK: lw.umin.aqrl
define i32 @rmw_32_umin_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 10)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_32_umin_seq_cst:
; CHECK: lw.umin.aqrl
define i32 @rmw_32_umin_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 10)
  %3 = trunc i64 %2 to i32
  ret i32 %3
}

; CHECK-LABEL: rmw_64_add_monotonic:
; CHECK: ld.add
define i64 @rmw_64_add_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 0)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_add_acquire:
; CHECK: ld.add.aq
define i64 @rmw_64_add_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 0)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_add_release:
; CHECK: ld.add.rl
define i64 @rmw_64_add_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 0)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_add_acq_rel:
; CHECK: ld.add.aqrl
define i64 @rmw_64_add_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 0)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_add_seq_cst:
; CHECK: ld.add.aqrl
define i64 @rmw_64_add_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 0)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_sub_monotonic:
; CHECK: ld.add
define i64 @rmw_64_sub_monotonic(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 0, i32 0)
  ret i64 %2
}

; CHECK-LABEL: rmw_64_sub_acquire:
; CHECK: ld.add.aq
define i64 @rmw_64_sub_acquire(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 2, i32 0)
  ret i64 %2
}

; CHECK-LABEL: rmw_64_sub_release:
; CHECK: ld.add.rl
define i64 @rmw_64_sub_release(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 1, i32 0)
  ret i64 %2
}

; CHECK-LABEL: rmw_64_sub_acq_rel:
; CHECK: ld.add.aqrl
define i64 @rmw_64_sub_acq_rel(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 3, i32 0)
  ret i64 %2
}

; CHECK-LABEL: rmw_64_sub_seq_cst:
; CHECK: ld.add.aqrl
define i64 @rmw_64_sub_seq_cst(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 4, i32 0)
  ret i64 %2
}

; CHECK-LABEL: rmw_64_and_monotonic:
; CHECK: ld.and
define i64 @rmw_64_and_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 5)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_and_acquire:
; CHECK: ld.and.aq
define i64 @rmw_64_and_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 5)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_and_release:
; CHECK: ld.and.rl
define i64 @rmw_64_and_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 5)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_and_acq_rel:
; CHECK: ld.and.aqrl
define i64 @rmw_64_and_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 5)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_and_seq_cst:
; CHECK: ld.and.aqrl
define i64 @rmw_64_and_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 5)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_or_monotonic:
; CHECK: ld.or
define i64 @rmw_64_or_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 6)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_or_acquire:
; CHECK: ld.or.aq
define i64 @rmw_64_or_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 6)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_or_release:
; CHECK: ld.or.rl
define i64 @rmw_64_or_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 6)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_or_acq_rel:
; CHECK: ld.or.aqrl
define i64 @rmw_64_or_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 6)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_or_seq_cst:
; CHECK: ld.or.aqrl
define i64 @rmw_64_or_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 6)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_xor_monotonic:
; CHECK: ld.xor
define i64 @rmw_64_xor_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 7)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_xor_acquire:
; CHECK: ld.xor.aq
define i64 @rmw_64_xor_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 7)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_xor_release:
; CHECK: ld.xor.rl
define i64 @rmw_64_xor_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 7)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_xor_acq_rel:
; CHECK: ld.xor.aqrl
define i64 @rmw_64_xor_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 7)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_xor_seq_cst:
; CHECK: ld.xor.aqrl
define i64 @rmw_64_xor_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 7)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_max_monotonic:
; CHECK: ld.smax
define i64 @rmw_64_max_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 9)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_max_acquire:
; CHECK: ld.smax.aq
define i64 @rmw_64_max_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 9)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_max_release:
; CHECK: ld.smax.rl
define i64 @rmw_64_max_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 9)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_max_acq_rel:
; CHECK: ld.smax.aqrl
define i64 @rmw_64_max_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 9)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_max_seq_cst:
; CHECK: ld.smax.aqrl
define i64 @rmw_64_max_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 9)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_min_monotonic:
; CHECK: ld.smin
define i64 @rmw_64_min_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 8)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_min_acquire:
; CHECK: ld.smin.aq
define i64 @rmw_64_min_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 8)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_min_release:
; CHECK: ld.smin.rl
define i64 @rmw_64_min_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 8)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_min_acq_rel:
; CHECK: ld.smin.aqrl
define i64 @rmw_64_min_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 8)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_min_seq_cst:
; CHECK: ld.smin.aqrl
define i64 @rmw_64_min_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 8)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umax_monotonic:
; CHECK: ld.umax
define i64 @rmw_64_umax_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 11)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umax_acquire:
; CHECK: ld.umax.aq
define i64 @rmw_64_umax_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 11)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umax_release:
; CHECK: ld.umax.rl
define i64 @rmw_64_umax_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 11)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umax_acq_rel:
; CHECK: ld.umax.aqrl
define i64 @rmw_64_umax_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 11)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umax_seq_cst:
; CHECK: ld.umax.aqrl
define i64 @rmw_64_umax_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 11)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umin_monotonic:
; CHECK: ld.umin
define i64 @rmw_64_umin_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 10)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umin_acquire:
; CHECK: ld.umin.aq
define i64 @rmw_64_umin_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 10)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umin_release:
; CHECK: ld.umin.rl
define i64 @rmw_64_umin_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 10)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umin_acq_rel:
; CHECK: ld.umin.aqrl
define i64 @rmw_64_umin_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 10)
  ret i64 %1
}

; CHECK-LABEL: rmw_64_umin_seq_cst:
; CHECK: ld.umin.aqrl
define i64 @rmw_64_umin_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 10)
  ret i64 %1
}

; CHECK-LABEL: unused_8_add_monotonic:
; CHECK: casb.intra
define void @unused_8_add_monotonic(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 0, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_8_add_release:
; CHECK: casb.rl.intra
define void @unused_8_add_release(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 1, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_8_sub_monotonic:
; CHECK: casb.intra
define void @unused_8_sub_monotonic(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 0, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_8_sub_release:
; CHECK: casb.rl.intra
define void @unused_8_sub_release(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 1, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: load_8_monotonic:
; CHECK: lr.b
define i8 @load_8_monotonic(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 1, i32 1, i32 0, i32 3)
  %2 = trunc i64 %1 to i8
  ret i8 %2
}

; CHECK-LABEL: load_8_acquire:
; CHECK: lr.b.aq
define i8 @load_8_acquire(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 1, i32 1, i32 2, i32 3)
  %2 = trunc i64 %1 to i8
  ret i8 %2
}

; CHECK-LABEL: load_8_seq_cst:
; CHECK: lr.b.aq
define i8 @load_8_seq_cst(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 1, i32 1, i32 4, i32 3)
  %2 = trunc i64 %1 to i8
  ret i8 %2
}

; CHECK-LABEL: store_8_monotonic:
; CHECK: swapb.intra
define void @store_8_monotonic(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 0, i32 1)
  ret void
}

; CHECK-LABEL: store_8_release:
; CHECK: swapb.rl
define void @store_8_release(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 1, i32 1)
  ret void
}

; CHECK-LABEL: store_8_seq_cst:
; CHECK: fence.d 3, 3
; CHECK: swapb.aqrl
define void @store_8_seq_cst(ptr %p, i8 %v) {
  %1 = zext i8 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 1, i32 1, i32 4, i32 1)
  ret void
}

; CHECK-LABEL: unused_16_add_monotonic:
; CHECK: cash.intra
define void @unused_16_add_monotonic(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 0, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_16_add_release:
; CHECK: cash.rl.intra
define void @unused_16_add_release(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 1, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_16_sub_monotonic:
; CHECK: cash.intra
define void @unused_16_sub_monotonic(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 0, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: unused_16_sub_release:
; CHECK: cash.rl.intra
define void @unused_16_sub_release(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 1, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret void
}

; CHECK-LABEL: load_16_monotonic:
; CHECK: lr.h
define i16 @load_16_monotonic(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 2, i32 1, i32 0, i32 3)
  %2 = trunc i64 %1 to i16
  ret i16 %2
}

; CHECK-LABEL: load_16_acquire:
; CHECK: lr.h.aq
define i16 @load_16_acquire(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 2, i32 1, i32 2, i32 3)
  %2 = trunc i64 %1 to i16
  ret i16 %2
}

; CHECK-LABEL: load_16_seq_cst:
; CHECK: lr.h.aq
define i16 @load_16_seq_cst(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 2, i32 1, i32 4, i32 3)
  %2 = trunc i64 %1 to i16
  ret i16 %2
}

; CHECK-LABEL: store_16_monotonic:
; CHECK: swaph.intra
define void @store_16_monotonic(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 0, i32 1)
  ret void
}

; CHECK-LABEL: store_16_release:
; CHECK: swaph.rl
define void @store_16_release(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 1, i32 1)
  ret void
}

; CHECK-LABEL: store_16_seq_cst:
; CHECK: fence.d 3, 3
; CHECK: swaph.aqrl
define void @store_16_seq_cst(ptr %p, i16 %v) {
  %1 = zext i16 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 2, i32 1, i32 4, i32 1)
  ret void
}

; CHECK-LABEL: unused_32_add_monotonic:
; CHECK: lw.add.intra
define void @unused_32_add_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 0)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_add_release:
; CHECK: lw.add.rl.intra
define void @unused_32_add_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 0)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_sub_monotonic:
; CHECK: lw.add.intra
define void @unused_32_sub_monotonic(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 0, i32 0)
  %4 = trunc i64 %3 to i32
  ret void
}

; CHECK-LABEL: unused_32_sub_release:
; CHECK: lw.add.rl.intra
define void @unused_32_sub_release(ptr %p, i32 %v) {
  %1 = sub i32 0, %v
  %2 = zext i32 %1 to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %2, i64 0, i32 4, i32 1, i32 1, i32 0)
  %4 = trunc i64 %3 to i32
  ret void
}

; CHECK-LABEL: load_32_monotonic:
; CHECK: lr.w
define i32 @load_32_monotonic(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 4, i32 1, i32 0, i32 3)
  %2 = trunc i64 %1 to i32
  ret i32 %2
}

; CHECK-LABEL: load_32_acquire:
; CHECK: lr.w.aq
define i32 @load_32_acquire(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 4, i32 1, i32 2, i32 3)
  %2 = trunc i64 %1 to i32
  ret i32 %2
}

; CHECK-LABEL: load_32_seq_cst:
; CHECK: lr.w.aq
define i32 @load_32_seq_cst(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 4, i32 1, i32 4, i32 3)
  %2 = trunc i64 %1 to i32
  ret i32 %2
}

; CHECK-LABEL: store_32_monotonic:
; CHECK: swapw.intra
define void @store_32_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 1)
  ret void
}

; CHECK-LABEL: store_32_release:
; CHECK: swapw.rl
define void @store_32_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 1)
  ret void
}

; CHECK-LABEL: store_32_seq_cst:
; CHECK: fence.d 3, 3
; CHECK: swapw.aqrl
define void @store_32_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 1)
  ret void
}

; CHECK-LABEL: unused_64_add_monotonic:
; CHECK: ld.add.intra
define void @unused_64_add_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 0)
  ret void
}

; CHECK-LABEL: unused_64_add_release:
; CHECK: ld.add.rl.intra
define void @unused_64_add_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 0)
  ret void
}

; CHECK-LABEL: unused_64_sub_monotonic:
; CHECK: ld.add.intra
define void @unused_64_sub_monotonic(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 0, i32 0)
  ret void
}

; CHECK-LABEL: unused_64_sub_release:
; CHECK: ld.add.rl.intra
define void @unused_64_sub_release(ptr %p, i64 %v) {
  %1 = sub i64 0, %v
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 8, i32 1, i32 1, i32 0)
  ret void
}

; CHECK-LABEL: load_64_monotonic:
; CHECK: lr.d
define i64 @load_64_monotonic(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 8, i32 1, i32 0, i32 3)
  ret i64 %1
}

; CHECK-LABEL: load_64_acquire:
; CHECK: lr.d.aq
define i64 @load_64_acquire(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 8, i32 1, i32 2, i32 3)
  ret i64 %1
}

; CHECK-LABEL: load_64_seq_cst:
; CHECK: lr.d.aq
define i64 @load_64_seq_cst(ptr %p) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 0, i64 0, i32 8, i32 1, i32 4, i32 3)
  ret i64 %1
}

; CHECK-LABEL: store_64_monotonic:
; CHECK: swapd.intra
define void @store_64_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 1)
  ret void
}

; CHECK-LABEL: store_64_release:
; CHECK: swapd.rl
define void @store_64_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 1)
  ret void
}

; CHECK-LABEL: store_64_seq_cst:
; CHECK: fence.d 3, 3
; CHECK: swapd.aqrl
define void @store_64_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 1)
  ret void
}

; CHECK-LABEL: loop_8_add:
; CHECK: casb.aqrl
define i8 @loop_8_add(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %14
}

; CHECK-LABEL: loop_8_sub:
; CHECK: casb.aqrl
define i8 @loop_8_sub(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %14
}

; CHECK-LABEL: loop_8_and:
; CHECK: casb.aqrl
define i8 @loop_8_and(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = and i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %14
}

; CHECK-LABEL: loop_8_or:
; CHECK: casb.aqrl
define i8 @loop_8_or(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = or i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %14
}

; CHECK-LABEL: loop_8_xor:
; CHECK: casb.aqrl
define i8 @loop_8_xor(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = xor i8 %loaded, %v
  %6 = zext i8 %loaded to i64
  %7 = zext i8 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 1, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i8
  %10 = insertvalue { i8, i1 } undef, i8 %9, 0
  %11 = icmp eq i8 %9, %loaded
  %12 = insertvalue { i8, i1 } %10, i1 %11, 1
  %13 = extractvalue { i8, i1 } %12, 1
  %14 = extractvalue { i8, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %14
}

; CHECK-LABEL: loop_8_min:
; CHECK: casb.aqrl
define i8 @loop_8_min(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp sle i8 %loaded, %v
  %new = select i1 %6, i8 %loaded, i8 %v
  %7 = zext i8 %loaded to i64
  %8 = zext i8 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 1, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i8
  %11 = insertvalue { i8, i1 } undef, i8 %10, 0
  %12 = icmp eq i8 %10, %loaded
  %13 = insertvalue { i8, i1 } %11, i1 %12, 1
  %14 = extractvalue { i8, i1 } %13, 1
  %15 = extractvalue { i8, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %15
}

; CHECK-LABEL: loop_8_max:
; CHECK: casb.aqrl
define i8 @loop_8_max(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp sgt i8 %loaded, %v
  %new = select i1 %6, i8 %loaded, i8 %v
  %7 = zext i8 %loaded to i64
  %8 = zext i8 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 1, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i8
  %11 = insertvalue { i8, i1 } undef, i8 %10, 0
  %12 = icmp eq i8 %10, %loaded
  %13 = insertvalue { i8, i1 } %11, i1 %12, 1
  %14 = extractvalue { i8, i1 } %13, 1
  %15 = extractvalue { i8, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %15
}

; CHECK-LABEL: loop_8_umin:
; CHECK: casb.aqrl
define i8 @loop_8_umin(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp ule i8 %loaded, %v
  %new = select i1 %6, i8 %loaded, i8 %v
  %7 = zext i8 %loaded to i64
  %8 = zext i8 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 1, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i8
  %11 = insertvalue { i8, i1 } undef, i8 %10, 0
  %12 = icmp eq i8 %10, %loaded
  %13 = insertvalue { i8, i1 } %11, i1 %12, 1
  %14 = extractvalue { i8, i1 } %13, 1
  %15 = extractvalue { i8, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %15
}

; CHECK-LABEL: loop_8_umax:
; CHECK: casb.aqrl
define i8 @loop_8_umax(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp ugt i8 %loaded, %v
  %new = select i1 %6, i8 %loaded, i8 %v
  %7 = zext i8 %loaded to i64
  %8 = zext i8 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 1, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i8
  %11 = insertvalue { i8, i1 } undef, i8 %10, 0
  %12 = icmp eq i8 %10, %loaded
  %13 = insertvalue { i8, i1 } %11, i1 %12, 1
  %14 = extractvalue { i8, i1 } %13, 1
  %15 = extractvalue { i8, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %15
}

; CHECK-LABEL: loop_8_nand:
; CHECK: casb.aqrl
define i8 @loop_8_nand(ptr %p, i8 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 1, i32 1)
  %3 = trunc i64 %2 to i8
  %4 = shl i8 %3, 0
  %5 = or i8 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i8 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = and i8 %loaded, %v
  %new = xor i8 %6, -1
  %7 = zext i8 %loaded to i64
  %8 = zext i8 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 1, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i8
  %11 = insertvalue { i8, i1 } undef, i8 %10, 0
  %12 = icmp eq i8 %10, %loaded
  %13 = insertvalue { i8, i1 } %11, i1 %12, 1
  %14 = extractvalue { i8, i1 } %13, 1
  %15 = extractvalue { i8, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i8 %15
}

; CHECK-LABEL: loop_16_add:
; CHECK: cash.aqrl
define i16 @loop_16_add(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = add i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %14
}

; CHECK-LABEL: loop_16_sub:
; CHECK: cash.aqrl
define i16 @loop_16_sub(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = sub i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %14
}

; CHECK-LABEL: loop_16_and:
; CHECK: cash.aqrl
define i16 @loop_16_and(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = and i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %14
}

; CHECK-LABEL: loop_16_or:
; CHECK: cash.aqrl
define i16 @loop_16_or(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = or i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %14
}

; CHECK-LABEL: loop_16_xor:
; CHECK: cash.aqrl
define i16 @loop_16_xor(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %14, %atomicrmw.start ]
  %new = xor i16 %loaded, %v
  %6 = zext i16 %loaded to i64
  %7 = zext i16 %new to i64
  %8 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %6, i64 %7, i32 2, i32 1, i32 3, i32 2)
  %9 = trunc i64 %8 to i16
  %10 = insertvalue { i16, i1 } undef, i16 %9, 0
  %11 = icmp eq i16 %9, %loaded
  %12 = insertvalue { i16, i1 } %10, i1 %11, 1
  %13 = extractvalue { i16, i1 } %12, 1
  %14 = extractvalue { i16, i1 } %12, 0
  br i1 %13, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %14
}

; CHECK-LABEL: loop_16_min:
; CHECK: cash.aqrl
define i16 @loop_16_min(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp sle i16 %loaded, %v
  %new = select i1 %6, i16 %loaded, i16 %v
  %7 = zext i16 %loaded to i64
  %8 = zext i16 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 2, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i16
  %11 = insertvalue { i16, i1 } undef, i16 %10, 0
  %12 = icmp eq i16 %10, %loaded
  %13 = insertvalue { i16, i1 } %11, i1 %12, 1
  %14 = extractvalue { i16, i1 } %13, 1
  %15 = extractvalue { i16, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %15
}

; CHECK-LABEL: loop_16_max:
; CHECK: cash.aqrl
define i16 @loop_16_max(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp sgt i16 %loaded, %v
  %new = select i1 %6, i16 %loaded, i16 %v
  %7 = zext i16 %loaded to i64
  %8 = zext i16 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 2, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i16
  %11 = insertvalue { i16, i1 } undef, i16 %10, 0
  %12 = icmp eq i16 %10, %loaded
  %13 = insertvalue { i16, i1 } %11, i1 %12, 1
  %14 = extractvalue { i16, i1 } %13, 1
  %15 = extractvalue { i16, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %15
}

; CHECK-LABEL: loop_16_umin:
; CHECK: cash.aqrl
define i16 @loop_16_umin(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp ule i16 %loaded, %v
  %new = select i1 %6, i16 %loaded, i16 %v
  %7 = zext i16 %loaded to i64
  %8 = zext i16 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 2, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i16
  %11 = insertvalue { i16, i1 } undef, i16 %10, 0
  %12 = icmp eq i16 %10, %loaded
  %13 = insertvalue { i16, i1 } %11, i1 %12, 1
  %14 = extractvalue { i16, i1 } %13, 1
  %15 = extractvalue { i16, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %15
}

; CHECK-LABEL: loop_16_umax:
; CHECK: cash.aqrl
define i16 @loop_16_umax(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = icmp ugt i16 %loaded, %v
  %new = select i1 %6, i16 %loaded, i16 %v
  %7 = zext i16 %loaded to i64
  %8 = zext i16 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 2, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i16
  %11 = insertvalue { i16, i1 } undef, i16 %10, 0
  %12 = icmp eq i16 %10, %loaded
  %13 = insertvalue { i16, i1 } %11, i1 %12, 1
  %14 = extractvalue { i16, i1 } %13, 1
  %15 = extractvalue { i16, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %15
}

; CHECK-LABEL: loop_16_nand:
; CHECK: cash.aqrl
define i16 @loop_16_nand(ptr %p, i16 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 2, i32 1)
  %3 = trunc i64 %2 to i16
  %4 = shl i16 %3, 0
  %5 = or i16 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i16 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = and i16 %loaded, %v
  %new = xor i16 %6, -1
  %7 = zext i16 %loaded to i64
  %8 = zext i16 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 2, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i16
  %11 = insertvalue { i16, i1 } undef, i16 %10, 0
  %12 = icmp eq i16 %10, %loaded
  %13 = insertvalue { i16, i1 } %11, i1 %12, 1
  %14 = extractvalue { i16, i1 } %13, 1
  %15 = extractvalue { i16, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i16 %15
}

; CHECK-LABEL: loop_32_nand:
; CHECK: casw.aqrl
define i32 @loop_32_nand(ptr %p, i32 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 4, i32 1)
  %3 = trunc i64 %2 to i32
  %4 = shl i32 %3, 0
  %5 = or i32 0, %4
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i32 [ %5, %0 ], [ %15, %atomicrmw.start ]
  %6 = and i32 %loaded, %v
  %new = xor i32 %6, -1
  %7 = zext i32 %loaded to i64
  %8 = zext i32 %new to i64
  %9 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %7, i64 %8, i32 4, i32 1, i32 3, i32 2)
  %10 = trunc i64 %9 to i32
  %11 = insertvalue { i32, i1 } undef, i32 %10, 0
  %12 = icmp eq i32 %10, %loaded
  %13 = insertvalue { i32, i1 } %11, i1 %12, 1
  %14 = extractvalue { i32, i1 } %13, 1
  %15 = extractvalue { i32, i1 } %13, 0
  br i1 %14, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i32 %15
}

; CHECK-LABEL: loop_64_nand:
; CHECK: casd.aqrl
define i64 @loop_64_nand(ptr %p, i64 %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 8, i32 1)
  %3 = shl i64 %2, 0
  %4 = or i64 0, %3
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi i64 [ %4, %0 ], [ %11, %atomicrmw.start ]
  %5 = and i64 %loaded, %v
  %new = xor i64 %5, -1
  %6 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %loaded, i64 %new, i32 8, i32 1, i32 3, i32 2)
  %7 = insertvalue { i64, i1 } undef, i64 %6, 0
  %8 = icmp eq i64 %6, %loaded
  %9 = insertvalue { i64, i1 } %7, i1 %8, 1
  %10 = extractvalue { i64, i1 } %9, 1
  %11 = extractvalue { i64, i1 } %9, 0
  br i1 %10, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret i64 %11
}


; A weak IR cmpxchg may use the strong native CAS. The expected high bit must
; be compared at the memory width (B/H zero-extend; W sign-extends).
; CHECK-LABEL: weak_byte:
; CHECK: casb.aq
; CHECK: cmp.eq
define i1 @weak_byte(ptr %p, i8 %expected, i8 %desired) {
  %1 = zext i8 %expected to i64
  %2 = zext i8 %desired to i64
  %3 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 %2, i32 1, i32 1, i32 2, i32 2)
  %4 = trunc i64 %3 to i8
  %5 = insertvalue { i8, i1 } undef, i8 %4, 0
  %6 = icmp eq i8 %4, %expected
  %7 = insertvalue { i8, i1 } %5, i1 %6, 1
  %ok = extractvalue { i8, i1 } %7, 1
  ret i1 %ok
}

; CHECK-LABEL: float_add:
; CHECK: casw.aqrl
define float @float_add(ptr %p, float %v) {
  %1 = getelementptr i8, ptr %p, i64 0
  %2 = call i64 @llvm.linx.scalar.load(ptr %1, i32 4, i32 1)
  %3 = trunc i64 %2 to i32
  %4 = shl i32 %3, 0
  %5 = or i32 0, %4
  %6 = bitcast i32 %5 to float
  br label %atomicrmw.start

atomicrmw.start:                                  ; preds = %atomicrmw.start, %0
  %loaded = phi float [ %6, %0 ], [ %18, %atomicrmw.start ]
  %new = fadd float %loaded, %v
  %7 = bitcast float %loaded to i32
  %8 = bitcast float %new to i32
  %9 = zext i32 %7 to i64
  %10 = zext i32 %8 to i64
  %11 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %9, i64 %10, i32 4, i32 1, i32 3, i32 2)
  %12 = trunc i64 %11 to i32
  %13 = insertvalue { i32, i1 } undef, i32 %12, 0
  %14 = icmp eq i32 %12, %7
  %15 = insertvalue { i32, i1 } %13, i1 %14, 1
  %16 = extractvalue { i32, i1 } %15, 1
  %17 = extractvalue { i32, i1 } %15, 0
  %18 = bitcast i32 %17 to float
  br i1 %16, label %atomicrmw.end, label %atomicrmw.start

atomicrmw.end:                                    ; preds = %atomicrmw.start
  ret float %18
}

; CHECK-LABEL: dead_acquire:
; CHECK: ld.add.aq
define void @dead_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 0)
  ret void
}

; CHECK-LABEL: dead_seq_cst:
; CHECK: fence.d 3, 3
; CHECK: ld.add.aqrl
; CHECK: fence.d 3, 3
define void @dead_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 0)
  ret void
}

; CHECK-LABEL: unused_32_and_monotonic:
; CHECK: lw.and.intra
define void @unused_32_and_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 5)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_and_release:
; CHECK: lw.and.rl.intra
define void @unused_32_and_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 5)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_and_acquire:
; CHECK: lw.and.aq
define void @unused_32_and_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 5)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_and_acq_rel:
; CHECK: lw.and.aqrl
define void @unused_32_and_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 5)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_and_seq_cst:
; CHECK: lw.and.aqrl
define void @unused_32_and_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 5)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_or_monotonic:
; CHECK: lw.or.intra
define void @unused_32_or_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 6)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_or_release:
; CHECK: lw.or.rl.intra
define void @unused_32_or_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 6)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_or_acquire:
; CHECK: lw.or.aq
define void @unused_32_or_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 6)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_or_acq_rel:
; CHECK: lw.or.aqrl
define void @unused_32_or_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 6)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_or_seq_cst:
; CHECK: lw.or.aqrl
define void @unused_32_or_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 6)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_xor_monotonic:
; CHECK: lw.xor.intra
define void @unused_32_xor_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 7)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_xor_release:
; CHECK: lw.xor.rl.intra
define void @unused_32_xor_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 7)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_xor_acquire:
; CHECK: lw.xor.aq
define void @unused_32_xor_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 7)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_xor_acq_rel:
; CHECK: lw.xor.aqrl
define void @unused_32_xor_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 7)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_xor_seq_cst:
; CHECK: lw.xor.aqrl
define void @unused_32_xor_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 7)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_min_monotonic:
; CHECK: lw.smin.intra
define void @unused_32_min_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 8)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_min_release:
; CHECK: lw.smin.rl.intra
define void @unused_32_min_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 8)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_min_acquire:
; CHECK: lw.smin.aq
define void @unused_32_min_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 8)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_min_acq_rel:
; CHECK: lw.smin.aqrl
define void @unused_32_min_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 8)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_min_seq_cst:
; CHECK: lw.smin.aqrl
define void @unused_32_min_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 8)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_max_monotonic:
; CHECK: lw.smax.intra
define void @unused_32_max_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 9)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_max_release:
; CHECK: lw.smax.rl.intra
define void @unused_32_max_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 9)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_max_acquire:
; CHECK: lw.smax.aq
define void @unused_32_max_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 9)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_max_acq_rel:
; CHECK: lw.smax.aqrl
define void @unused_32_max_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 9)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_max_seq_cst:
; CHECK: lw.smax.aqrl
define void @unused_32_max_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 9)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umin_monotonic:
; CHECK: lw.umin.intra
define void @unused_32_umin_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 10)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umin_release:
; CHECK: lw.umin.rl.intra
define void @unused_32_umin_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 10)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umin_acquire:
; CHECK: lw.umin.aq
define void @unused_32_umin_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 10)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umin_acq_rel:
; CHECK: lw.umin.aqrl
define void @unused_32_umin_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 10)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umin_seq_cst:
; CHECK: lw.umin.aqrl
define void @unused_32_umin_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 10)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umax_monotonic:
; CHECK: lw.umax.intra
define void @unused_32_umax_monotonic(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 0, i32 11)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umax_release:
; CHECK: lw.umax.rl.intra
define void @unused_32_umax_release(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 1, i32 11)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umax_acquire:
; CHECK: lw.umax.aq
define void @unused_32_umax_acquire(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 2, i32 11)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umax_acq_rel:
; CHECK: lw.umax.aqrl
define void @unused_32_umax_acq_rel(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 3, i32 11)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_32_umax_seq_cst:
; CHECK: lw.umax.aqrl
define void @unused_32_umax_seq_cst(ptr %p, i32 %v) {
  %1 = zext i32 %v to i64
  %2 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %1, i64 0, i32 4, i32 1, i32 4, i32 11)
  %3 = trunc i64 %2 to i32
  ret void
}

; CHECK-LABEL: unused_64_and_monotonic:
; CHECK: ld.and.intra
define void @unused_64_and_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 5)
  ret void
}

; CHECK-LABEL: unused_64_and_release:
; CHECK: ld.and.rl.intra
define void @unused_64_and_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 5)
  ret void
}

; CHECK-LABEL: unused_64_and_acquire:
; CHECK: ld.and.aq
define void @unused_64_and_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 5)
  ret void
}

; CHECK-LABEL: unused_64_and_acq_rel:
; CHECK: ld.and.aqrl
define void @unused_64_and_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 5)
  ret void
}

; CHECK-LABEL: unused_64_and_seq_cst:
; CHECK: ld.and.aqrl
define void @unused_64_and_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 5)
  ret void
}

; CHECK-LABEL: unused_64_or_monotonic:
; CHECK: ld.or.intra
define void @unused_64_or_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 6)
  ret void
}

; CHECK-LABEL: unused_64_or_release:
; CHECK: ld.or.rl.intra
define void @unused_64_or_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 6)
  ret void
}

; CHECK-LABEL: unused_64_or_acquire:
; CHECK: ld.or.aq
define void @unused_64_or_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 6)
  ret void
}

; CHECK-LABEL: unused_64_or_acq_rel:
; CHECK: ld.or.aqrl
define void @unused_64_or_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 6)
  ret void
}

; CHECK-LABEL: unused_64_or_seq_cst:
; CHECK: ld.or.aqrl
define void @unused_64_or_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 6)
  ret void
}

; CHECK-LABEL: unused_64_xor_monotonic:
; CHECK: ld.xor.intra
define void @unused_64_xor_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 7)
  ret void
}

; CHECK-LABEL: unused_64_xor_release:
; CHECK: ld.xor.rl.intra
define void @unused_64_xor_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 7)
  ret void
}

; CHECK-LABEL: unused_64_xor_acquire:
; CHECK: ld.xor.aq
define void @unused_64_xor_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 7)
  ret void
}

; CHECK-LABEL: unused_64_xor_acq_rel:
; CHECK: ld.xor.aqrl
define void @unused_64_xor_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 7)
  ret void
}

; CHECK-LABEL: unused_64_xor_seq_cst:
; CHECK: ld.xor.aqrl
define void @unused_64_xor_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 7)
  ret void
}

; CHECK-LABEL: unused_64_min_monotonic:
; CHECK: ld.smin.intra
define void @unused_64_min_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 8)
  ret void
}

; CHECK-LABEL: unused_64_min_release:
; CHECK: ld.smin.rl.intra
define void @unused_64_min_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 8)
  ret void
}

; CHECK-LABEL: unused_64_min_acquire:
; CHECK: ld.smin.aq
define void @unused_64_min_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 8)
  ret void
}

; CHECK-LABEL: unused_64_min_acq_rel:
; CHECK: ld.smin.aqrl
define void @unused_64_min_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 8)
  ret void
}

; CHECK-LABEL: unused_64_min_seq_cst:
; CHECK: ld.smin.aqrl
define void @unused_64_min_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 8)
  ret void
}

; CHECK-LABEL: unused_64_max_monotonic:
; CHECK: ld.smax.intra
define void @unused_64_max_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 9)
  ret void
}

; CHECK-LABEL: unused_64_max_release:
; CHECK: ld.smax.rl.intra
define void @unused_64_max_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 9)
  ret void
}

; CHECK-LABEL: unused_64_max_acquire:
; CHECK: ld.smax.aq
define void @unused_64_max_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 9)
  ret void
}

; CHECK-LABEL: unused_64_max_acq_rel:
; CHECK: ld.smax.aqrl
define void @unused_64_max_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 9)
  ret void
}

; CHECK-LABEL: unused_64_max_seq_cst:
; CHECK: ld.smax.aqrl
define void @unused_64_max_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 9)
  ret void
}

; CHECK-LABEL: unused_64_umin_monotonic:
; CHECK: ld.umin.intra
define void @unused_64_umin_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 10)
  ret void
}

; CHECK-LABEL: unused_64_umin_release:
; CHECK: ld.umin.rl.intra
define void @unused_64_umin_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 10)
  ret void
}

; CHECK-LABEL: unused_64_umin_acquire:
; CHECK: ld.umin.aq
define void @unused_64_umin_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 10)
  ret void
}

; CHECK-LABEL: unused_64_umin_acq_rel:
; CHECK: ld.umin.aqrl
define void @unused_64_umin_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 10)
  ret void
}

; CHECK-LABEL: unused_64_umin_seq_cst:
; CHECK: ld.umin.aqrl
define void @unused_64_umin_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 10)
  ret void
}

; CHECK-LABEL: unused_64_umax_monotonic:
; CHECK: ld.umax.intra
define void @unused_64_umax_monotonic(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 0, i32 11)
  ret void
}

; CHECK-LABEL: unused_64_umax_release:
; CHECK: ld.umax.rl.intra
define void @unused_64_umax_release(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 1, i32 11)
  ret void
}

; CHECK-LABEL: unused_64_umax_acquire:
; CHECK: ld.umax.aq
define void @unused_64_umax_acquire(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 2, i32 11)
  ret void
}

; CHECK-LABEL: unused_64_umax_acq_rel:
; CHECK: ld.umax.aqrl
define void @unused_64_umax_acq_rel(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 3, i32 11)
  ret void
}

; CHECK-LABEL: unused_64_umax_seq_cst:
; CHECK: ld.umax.aqrl
define void @unused_64_umax_seq_cst(ptr %p, i64 %v) {
  %1 = call i64 @llvm.linx.scalar.atomic(ptr %p, i64 %v, i64 0, i32 8, i32 1, i32 4, i32 11)
  ret void
}

; Each operation explicitly selects IntraCore; ordinary atomic defaults are
; covered in scalar-shareability-default.ll.
declare i64 @llvm.linx.scalar.atomic(ptr, i64, i64, i32 immarg, i32 immarg, i32 immarg, i32 immarg)

declare i64 @llvm.linx.scalar.load(ptr, i32 immarg, i32 immarg)
