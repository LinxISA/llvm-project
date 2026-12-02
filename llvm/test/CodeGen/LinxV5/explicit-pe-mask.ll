; RUN: llc -mtriple=linx64v5 -mattr=-relax -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false -filetype=asm %s -o %t.s
; RUN: llc -mtriple=linx64v5 -mattr=-relax -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false -filetype=obj %s -o %t.direct.o
; RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.s -o %t.roundtrip.o
; RUN: llvm-objcopy --dump-section=.text=%t.direct.text %t.direct.o
; RUN: llvm-objcopy --dump-section=.text=%t.roundtrip.text %t.roundtrip.o
; RUN: cmp %t.direct.text %t.roundtrip.text
; RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.direct.o | FileCheck %s

; CHECK-LABEL: <pe0_first>:
; CHECK: B.IOT mask=1000, last, ->t<128B>
; CHECK-LABEL: <all_pes>:
; CHECK: B.IOT mask=1111, last, ->t<128B>
; CHECK-LABEL: <pe0_last>:
; CHECK: B.IOT mask=1000, last, ->t<128B>

define void @pe0_first() {
  call void asm sideeffect "BSTART.TEPL TADD, U32\0AB.IOT mask=1000, last, ->t<128B>\0ABSTOP", ""()
  ret void
}

define void @all_pes() {
  call void asm sideeffect "BSTART.TEPL TADD, U32\0AB.IOT mask=1111, last, ->t<128B>\0ABSTOP", ""()
  ret void
}

define void @pe0_last() {
  call void asm sideeffect "BSTART.TEPL TADD, U32\0AB.IOT mask=1000, last, ->t<128B>\0ABSTOP", ""()
  ret void
}

; Codegen-only Shared transfer pseudos use the same expansion for direct
; objects and text assembly. A complete Shared publication without B.ASSEMBLE
; has one publishing PE. Each Local result is consumed only on the PEs that
; produced it. These compile-only checks verify masks and encoding agreement;
; they do not establish runtime transfer or lifetime correctness.
; A partial PE read retains the Shared source even at its final MIR use.
; The ordinary blk.tstore intrinsic has no PE mask operand, so use explicit
; inline assembly to consume PE0-only results with the matching mask.
; CHECK-LABEL: <transfer_pe0>:
; CHECK: B.IOT mask=1111, last, ->t<512B>
; CHECK: B.IOS mask=1000, ->S0<512B>
; CHECK-NEXT: B.IOT {{.*}}mask=1000, last
; CHECK: B.IOS S0.reuse, mask=1000
; CHECK-NEXT: B.IOT mask=1000, last, ->t<512B>
; CHECK: BSTART.TSTORE FP32
; CHECK: B.IOT {{.*}}mask=1000, last
define void @transfer_pe0(ptr %in, ptr %out) {
  %src = call <128 x float> @llvm.linx.blk.tload.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, i64 0, ptr %in, i64 0)
  %shared = call i64 @llvm.linx.v5.shared.l2s.publish.v128f32(i64 1, i64 8, <128 x float> %src)
  %result = call <128 x float> @llvm.linx.v5.shared.s2l.extract.v128f32(i64 %shared, i64 1, i64 8)
  call void asm sideeffect "BSTART.TLSU TSTORE, FP32\0AB.DIM zero, 1, ->lb0\0AB.DIM zero, 1, ->lb1\0AB.IOT $0, mask=1000, last\0AB.IOR [$1], []", "@2Tr,r,~{memory}"(<128 x float> %result, ptr %out)
  ret void
}

; CHECK-LABEL: <transfer_all_pes>:
; CHECK: B.IOS mask=1000, ->S0<512B>
; CHECK-NEXT: B.IOT {{.*}}mask=1000, last
; CHECK: B.IOS S0, mask=1111
; CHECK-NEXT: B.IOT mask=1111, last, ->t<512B>
; CHECK: BSTART.TSTORE FP32
; CHECK: B.IOT {{.*}}mask=1111, last
define void @transfer_all_pes(ptr %in, ptr %out) {
  %src = call <128 x float> @llvm.linx.blk.tload.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, i64 0, ptr %in, i64 0)
  %shared = call i64 @llvm.linx.v5.shared.l2s.publish.v128f32(i64 1, i64 8, <128 x float> %src)
  %result = call <128 x float> @llvm.linx.v5.shared.s2l.extract.v128f32(i64 %shared, i64 1, i64 15)
  call void @llvm.linx.blk.tstore.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, ptr %out, i64 0, <128 x float> %result)
  ret void
}

declare <128 x float> @llvm.linx.blk.tload.v128f32(i64, i64, i64, i64, i64, i64, ptr, i64)
declare void @llvm.linx.blk.tstore.v128f32(i64, i64, i64, i64, i64, ptr, i64, <128 x float>)
declare i64 @llvm.linx.v5.shared.l2s.publish.v128f32(i64, i64, <128 x float>)
declare <128 x float> @llvm.linx.v5.shared.s2l.extract.v128f32(i64, i64, i64)

; One PE publishes the whole Shared parent. PE0 reads it with .reuse and
; consumes its Local result with mask=8; the final all-PE read is consumed
; by the ordinary all-PE store.
; CHECK-LABEL: <transfer_reuse>:
; CHECK: B.IOS mask=1000, ->S0<512B>
; CHECK-NEXT: B.IOT {{.*}}mask=1000, last
; CHECK: B.IOS S0.reuse, mask=1000
; CHECK-NEXT: B.IOT mask=1000, last, ->t<512B>
; CHECK: BSTART.TSTORE FP32
; CHECK: B.IOT {{.*}}mask=1000, last
; CHECK: B.IOS S0, mask=1111
; CHECK-NEXT: B.IOT mask=1111, last, ->t<512B>
; CHECK: BSTART.TSTORE FP32
; CHECK: B.IOT {{.*}}mask=1111, last
define void @transfer_reuse(ptr %in, ptr %out) {
  %src = call <128 x float> @llvm.linx.blk.tload.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, i64 0, ptr %in, i64 0)
  %shared = call i64 @llvm.linx.v5.shared.l2s.publish.v128f32(i64 1, i64 8, <128 x float> %src)
  %first = call <128 x float> @llvm.linx.v5.shared.s2l.extract.v128f32(i64 %shared, i64 1, i64 8)
  call void asm sideeffect "BSTART.TLSU TSTORE, FP32\0AB.DIM zero, 1, ->lb0\0AB.DIM zero, 1, ->lb1\0AB.IOT $0, mask=1000, last\0AB.IOR [$1], []", "@2Tr,r,~{memory}"(<128 x float> %first, ptr %out)
  %last = call <128 x float> @llvm.linx.v5.shared.s2l.extract.v128f32(i64 %shared, i64 1, i64 15)
  call void @llvm.linx.blk.tstore.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, ptr %out, i64 0, <128 x float> %last)
  ret void
}

; CHECK-LABEL: <gmov_pe0>:
; CHECK: BSTART.GMOV FP32
; CHECK-NEXT: B.IOT {{.*}}mask=1000, last, ->t<512B>
; CHECK: BSTART.TSTORE FP32
; CHECK: B.IOT {{.*}}mask=1000, last
define void @gmov_pe0(ptr %in, ptr %out, i64 %peer) {
  %src = call <128 x float> @llvm.linx.blk.tload.v128f32(i64 1, i64 1, i64 1, i64 1, i64 0, i64 0, ptr %in, i64 0)
  %result = call <128 x float> @llvm.linx.v5.gmov.v128f32(i64 1, i64 8, i64 %peer, <128 x float> %src)
  call void asm sideeffect "BSTART.TLSU TSTORE, FP32\0AB.DIM zero, 1, ->lb0\0AB.DIM zero, 1, ->lb1\0AB.IOT $0, mask=1000, last\0AB.IOR [$1], []", "@2Tr,r,~{memory}"(<128 x float> %result, ptr %out)
  ret void
}

declare <128 x float> @llvm.linx.v5.gmov.v128f32(i64, i64, i64, <128 x float>)
