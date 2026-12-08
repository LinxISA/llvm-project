; RUN: split-file %s %t
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-tile-contract-verify -disable-output %t/argument.ll 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-tile-contract-verify -disable-output %t/predicate.ll 2>&1 | FileCheck %s
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-tile-contract-verify -disable-output %t/callsite.ll 2>&1 | FileCheck %s --check-prefix=CALLSITE
; RUN: opt -mtriple=linx64v5 -passes=linx-v5-tile-contract-verify -disable-output %t/ordinary.ll
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-tile-contract-verify -disable-output %t/live-load.ll 2>&1 | FileCheck %s
; RUN: opt -mtriple=linx64v5 -enable-all-vector-as-tilereg=true -passes=linx-v5-tile-contract-verify -disable-output %t/local-memory.ll
; RUN: not opt -mtriple=linx64v5 -enable-all-vector-as-tilereg=true -passes=linx-v5-tile-contract-verify -disable-output %t/native-live-load.ll 2>&1 | FileCheck %s
; CHECK: Local Tile ABI cannot preserve another live Tile across a call
; CALLSITE: Local Tile ABI call result requires inreg

;--- callsite.ll
declare inreg <128 x i32> @callsite_helper(<128 x i32>) #0
define void @missing_callsite_marker(<128 x i32> %arg) {
  %result = call <128 x i32> @callsite_helper(<128 x i32> %arg)
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- local-memory.ll
; Independent 512 B Tile loads/stores are legal on either side of a call.
; Neither value is live across the call.
declare inreg <128 x i32> @local_helper(<128 x i32>) #0
define void @local_memory(ptr %src, ptr %dst, <128 x i32> %arg) {
  %before = load volatile <128 x i32>, ptr %src, align 128
  store volatile <128 x i32> %before, ptr %dst, align 128
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  %after = load volatile <128 x i32>, ptr %src, align 128
  store volatile <128 x i32> %after, ptr %dst, align 128
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- native-live-load.ll
; A native Tile loaded before and stored after the call must still fail.
declare inreg <128 x i32> @local_helper(<128 x i32>) #0
define void @native_live_load(ptr %src, ptr %dst, <128 x i32> %arg) {
  %tile = load volatile <128 x i32>, ptr %src, align 128
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  store volatile <128 x i32> %tile, ptr %dst, align 128
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- argument.ll
; Values live across the boundary are not restricted to the element profiles.
declare <128 x i32> @local_helper(<128 x i32>) #0
define void @live_argument(<16384 x float> %wide, <128 x i32> %arg) {
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  call void asm sideeffect "", "@2Tr"(<16384 x float> %wide)
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- predicate.ll
; The physical U32-word carrier contains packed Predicate storage.
declare <128 x i32> @local_helper(<128 x i32>) #0
define void @live_predicate(<2048 x i32> %a, <128 x i32> %arg) {
  %p = call <512 x i32> asm sideeffect "BSTART.TEPL TCMP, U32\0AB.DATR NORM, DTYPE_NONE, Zero, EQ, RNONE\0AB.DIM zero, 2048, ->LB0\0AB.DIM zero, 1, ->LB1\0AB.DIM zero, 2048, ->LB2\0AB.IOT $1, $2, mask=1111, last, ->$0<${3:Z}>", "=@2Tr,@2Tr,@2Tr,i"(<2048 x i32> %a, <2048 x i32> %a, i32 5)
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  call void asm sideeffect "", "@2Tr"(<512 x i32> %p)
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- ordinary.ll
; No native Tile register contract: this small vector may stay live across a
; Tile call and be stored afterwards. A vector type alone is not a Tile.
declare inreg <128 x i32> @local_helper(<128 x i32>) #0
define void @ordinary_vector(ptr %src, ptr %dst, <128 x i32> %arg) {
  %small = load volatile <2 x i32>, ptr %src, align 8
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  store volatile <2 x i32> %small, ptr %dst, align 8
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }

;--- live-load.ll
; A load that feeds a Tr operand through a select is a Tile carrier even
; without all-vector-as-tilereg. Its value cannot live across the call.
declare inreg <128 x i32> @local_helper(<128 x i32>) #0
define void @live_loaded_tile(ptr %src, <128 x i32> %arg, i1 %choose) {
  %tile = load <128 x i32>, ptr %src, align 128
  %r = call inreg <128 x i32> @local_helper(<128 x i32> %arg)
  %selected = select i1 %choose, <128 x i32> %tile, <128 x i32> zeroinitializer
  call void asm sideeffect "", "@2Tr"(<128 x i32> %selected)
  ret void
}
attributes #0 = { "linx-local-tile-abi"="0:128:128" }
