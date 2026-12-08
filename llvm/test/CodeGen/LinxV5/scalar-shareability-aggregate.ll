; RUN: opt -mtriple=linx64v5 -passes='default<O0>' -S %s | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -filetype=obj %s -o %t.o

target datalayout = "e-p:64:64-i64:64-n32:64-S128"

%Record = type { i8, [2 x i64] }

declare i64 @llvm.linx.scalar.load(ptr, i32 immarg, i32 immarg)
declare void @llvm.linx.scalar.store(ptr, i64, i32 immarg, i32 immarg)

; Copy only fields: struct padding is not part of the value. The program
; selects IntraCore independently for every source and destination access.
define void @copy_record(ptr %out, ptr %in) {
  %a = call i64 @llvm.linx.scalar.load(ptr %in, i32 1, i32 1)
  %in_b = getelementptr %Record, ptr %in, i32 0, i32 1, i32 0
  %b = call i64 @llvm.linx.scalar.load(ptr %in_b, i32 8, i32 1)
  %in_c = getelementptr %Record, ptr %in, i32 0, i32 1, i32 1
  %c = call i64 @llvm.linx.scalar.load(ptr %in_c, i32 8, i32 1)
  call void @llvm.linx.scalar.store(ptr %out, i64 %a, i32 1, i32 1)
  %out_b = getelementptr %Record, ptr %out, i32 0, i32 1, i32 0
  call void @llvm.linx.scalar.store(ptr %out_b, i64 %b, i32 8, i32 1)
  %out_c = getelementptr %Record, ptr %out, i32 0, i32 1, i32 1
  call void @llvm.linx.scalar.store(ptr %out_c, i64 %c, i32 8, i32 1)
  ret void
}

; CHECK-LABEL: define void @copy_record(
; CHECK: call i64 @llvm.linx.scalar.load(ptr {{.*}}, i32 1, i32 1)
; CHECK: call i64 @llvm.linx.scalar.load(ptr {{.*}}, i32 8, i32 1)
; CHECK: call i64 @llvm.linx.scalar.load(ptr {{.*}}, i32 8, i32 1)
; CHECK: call void @llvm.linx.scalar.store(ptr {{.*}}, i64 {{.*}}, i32 1, i32 1)
; CHECK: call void @llvm.linx.scalar.store(ptr {{.*}}, i64 {{.*}}, i32 8, i32 1)
; CHECK: call void @llvm.linx.scalar.store(ptr {{.*}}, i64 {{.*}}, i32 8, i32 1)
