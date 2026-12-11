; RUN: split-file %s %t
; RUN: not llc -mtriple=linx64v5-unknown-linux-musl -O2 -enable-all-vector-as-tilereg=true -linxv5-enable-tile-clock-hand=true %t/conflict.ll -o /dev/null 2>&1 | FileCheck %s --check-prefix=CONFLICT --implicit-check-not="LLVM ERROR" --implicit-check-not="Stack dump"
; RUN: not llc -mtriple=linx64v5-unknown-linux-musl -O2 -enable-all-vector-as-tilereg=true -linxv5-enable-tile-clock-hand=true %t/acc_t.ll -o /dev/null 2>&1 | FileCheck %s --check-prefix=ACC-T --implicit-check-not="LLVM ERROR" --implicit-check-not="Stack dump"
; RUN: not llc -mtriple=linx64v5-unknown-linux-musl -O2 -enable-all-vector-as-tilereg=true -linxv5-enable-tile-clock-hand=true %t/overflow.ll -o /dev/null 2>&1 | FileCheck %s --check-prefix=OVERFLOW --implicit-check-not="LLVM ERROR" --implicit-check-not="Stack dump"

;--- conflict.ll
target triple = "linx64v5-unknown-linux-musl"
declare <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half>, i32, i32)

; CONFLICT: error: {{.*}}conflicting strict Local Tile hand annotations (U vs M)
define void @test_phi_strict_conflict(i1 %cond, ptr %base, i64 %stride) {
entry:
  br i1 %cond, label %left, label %right
left:
  %l0 = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %l1 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %l0, i32 2, i32 1)
  br label %join
right:
  %r0 = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %r1 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %r0, i32 3, i32 1)
  br label %join
join:
  %tile = phi <128 x half> [ %l1, %left ], [ %r1, %right ]
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %tile, i32 4, ptr %base, i64 %stride)
  ret void
}

;--- acc_t.ll
target triple = "linx64v5-unknown-linux-musl"
declare <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half>, i32, i32)

; ACC-T: error: {{.*}}strict Local Tile hand T violates matrix accumulator ISA legality
define void @test_strict_acc_t_error(ptr %base, i64 %stride) {
entry:
  %acc0 = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %acc = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %acc0, i32 1, i32 1)
  %a = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %b = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %out = call <128 x half> asm sideeffect "BSTART.CUBE TMATMUL.ACC, FP16\0AB.DIM zero, 32, ->lb0\0AB.DIM zero, 2, ->lb1\0AB.DIM zero, 32, ->lb2\0AB.IOT $1, mask=1111\0AB.IOT $2, $3, mask=1111, last, ->$0<256B>\0A", "=@2Tr,@2Tr,@2Tr,@2Tr"( <128 x half> %acc, <128 x half> %a, <128 x half> %b )
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %out, i32 4, ptr %base, i64 %stride)
  ret void
}

;--- overflow.ll
target triple = "linx64v5-unknown-linux-musl"
declare <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half>, i32, i32)

; OVERFLOW: error: {{.*}}strict Local Tile hand U exceeds 15-slot allocatable hardware window capacity
define void @test_strict_overflow_error(ptr %base, i64 %stride) {
entry:
  %v0_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v0 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v0_raw, i32 2, i32 1)
  %v1_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v1 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v1_raw, i32 2, i32 1)
  %v2_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v2 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v2_raw, i32 2, i32 1)
  %v3_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v3 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v3_raw, i32 2, i32 1)
  %v4_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v4 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v4_raw, i32 2, i32 1)
  %v5_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v5 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v5_raw, i32 2, i32 1)
  %v6_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v6 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v6_raw, i32 2, i32 1)
  %v7_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v7 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v7_raw, i32 2, i32 1)
  %v8_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v8 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v8_raw, i32 2, i32 1)
  %v9_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v9 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v9_raw, i32 2, i32 1)
  %v10_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v10 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v10_raw, i32 2, i32 1)
  %v11_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v11 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v11_raw, i32 2, i32 1)
  %v12_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v12 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v12_raw, i32 2, i32 1)
  %v13_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v13 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v13_raw, i32 2, i32 1)
  %v14_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v14 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v14_raw, i32 2, i32 1)
  %v15_raw = call <128 x half> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32.normal, Zero\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0AB.IOR [$1,$2], []\0A", "=@2Tr,r,r,i,i,~{memory}"(ptr %base, i64 %stride, i32 4, i32 2)
  %v15 = call <128 x half> @llvm.linx.tile.hand.hint.v128f16(<128 x half> %v15_raw, i32 2, i32 1)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v0, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v1, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v2, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v3, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v4, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v5, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v6, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v7, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v8, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v9, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v10, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v11, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v12, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v13, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v14, i32 4, ptr %base, i64 %stride)
  call void asm sideeffect "BSTART.TLSU TSTORE, ${1:D}\0AB.DATR M322ND.normal, Null\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$2,$3], []\0A", "@2Tr,i,r,r,~{memory}"(<128 x half> %v15, i32 4, ptr %base, i64 %stride)
  ret void
}
