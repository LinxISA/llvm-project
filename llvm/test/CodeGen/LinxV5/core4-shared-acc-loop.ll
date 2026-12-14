; RUN: llc -mtriple=linx64v5 -O2 -mattr=+core4-smt2-placement -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false -filetype=obj %s -o %t
; RUN: llvm-objdump -d --mattr=+core4-smt2-placement --disassembler-options=no-tile-macros %t | FileCheck %s
;
; Carry the same 128x64 FP32 accumulator through the loop. A retaining
; copy on every back edge can pin a new 32 KiB generation each iteration.
; CHECK-LABEL: <shared_acc_loop>:
; CHECK: BSTART.TMATMUL
; The loop PHI needs a distinct hand for the early-clobber result.
; CHECK: BSTART.TMOV FP32
; CHECK: B.IOT t#1, mask=1111, last, ->u<32KB>
; CHECK: BSTART.TMATMUL.ACC
; CHECK-NOT: BSTART.TMOV
; CHECK: BSTART.TSTORE

target triple = "linx64v5-unknown-linux-musl"

define void @shared_acc_loop(ptr %pa, ptr %pb, ptr %out, i64 %count) {
entry:
  %a = call i64 asm sideeffect "BSTART.TLSU TLOAD, BF16\0AB.DIM zero, 64, ->lb0\0AB.DIM zero, 128, ->lb1\0AB.DIM zero, 64, ->lb2\0AB.IOS mask=1111, ->${0:S}<${2:Z}>\0AB.IOR [$1], []\0A", "=&@2Sr,r,i,~{memory}"(ptr %pa, i32 8)
  %b = call i64 asm sideeffect "BSTART.TLSU TLOAD, BF16\0AB.DIM zero, 64, ->lb0\0AB.DIM zero, 64, ->lb1\0AB.DIM zero, 64, ->lb2\0AB.IOS mask=1111, ->${0:S}<${2:Z}>\0AB.IOR [$1], []\0A", "=&@2Sr,r,i,~{memory}"(ptr %pb, i32 7)
  %init = call <8192 x float> asm sideeffect "BSTART.CUBE TMATMUL, BF16\0AB.DATR BF16, byte0, Zero, RNONE, NOSAT\0AB.FPATR 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\0AB.DIM $3, 0, ->lb0\0AB.DIM $4, 0, ->lb1\0AB.DIM $5, 0, ->lb2\0AB.IOS ${1:S}, mask=1111\0AB.IOS ${2:S}, mask=1111\0AB.IOT mask=1111, last, ->$0<${6:Z}>\0A", "=&@2Tr,@2Sr,@2Sr,r,r,r,i,~{memory}"(i64 %a, i64 %b, i64 128, i64 64, i64 64, i32 9)
  br label %loop
loop:
  %acc = phi <8192 x float> [ %init, %entry ], [ %next, %loop ]
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %next = call <8192 x float> asm sideeffect "BSTART.CUBE TMATMUL.ACC, BF16\0AB.DATR BF16, byte0, Zero, RNONE, NOSAT\0AB.FPATR 0, 0, 0, 0, 0, 0, 0, 0, 0, 0\0AB.DIM $4, 0, ->lb0\0AB.DIM $5, 0, ->lb1\0AB.DIM $6, 0, ->lb2\0AB.IOS ${2:S}, mask=1111\0AB.IOS ${3:S}, mask=1111\0AB.IOT $1, mask=1111, last, ->$0<${7:Z}>\0A", "=&@2Tr,@2Tr,@2Sr,@2Sr,r,r,r,i,~{memory}"(<8192 x float> %acc, i64 %a, i64 %b, i64 128, i64 64, i64 64, i32 9)
  %inc = add i64 %i, 1
  %more = icmp ult i64 %inc, %count
  br i1 %more, label %loop, label %exit
exit:
  call void asm sideeffect "BSTART.TLSU TSTORE, FP32\0AB.DATR M322ND, Zero\0AB.DIM zero, 64, ->lb0\0AB.DIM zero, 128, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1], []\0A", "@2Tr,r,~{memory}"(<8192 x float> %next, ptr %out)
  ret void
}
