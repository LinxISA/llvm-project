; RUN: llc -mtriple=linx64v5-unknown-linux-musl -O2 -enable-all-vector-as-tilereg=true %s -o - | FileCheck %s --implicit-check-not=TILE_HAND_HINT
; RUN: llc -mtriple=linx64v5-unknown-linux-musl -O0 -enable-all-vector-as-tilereg=true %s -o - | FileCheck %s --implicit-check-not=TILE_HAND_HINT
; RUN: llc -mtriple=linx64v5-unknown-linux-musl -O2 -enable-all-vector-as-tilereg=false %s -o - | FileCheck %s --implicit-check-not=TILE_HAND_HINT

target triple = "linx64v5-unknown-linux-musl"

declare <4 x float> @llvm.linx.tile.hand.hint.v4f32(<4 x float>, i32, i32)

; Non-Tile small vectors (< 128 bytes) or -enable-all-vector-as-tilereg=false
; must safely fold @llvm.linx.tile.hand.hint away as a no-op without crashing ISel.
; CHECK-LABEL: test_small_vec_noop:
; CHECK: C.BSTART.STD RET
define void @test_small_vec_noop(ptr %src, ptr %dst) {
entry:
  %v = load <4 x float>, ptr %src, align 16
  %h = call <4 x float> @llvm.linx.tile.hand.hint.v4f32(<4 x float> %v, i32 2, i32 0)
  store <4 x float> %h, ptr %dst, align 16
  ret void
}
