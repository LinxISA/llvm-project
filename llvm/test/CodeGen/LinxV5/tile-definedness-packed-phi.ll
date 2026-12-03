; RUN: llc -mtriple=linx64v5-unknown-linux-musl -mattr=+relax -O2 \
; RUN:   -enable-all-vector-as-tilereg=true -filetype=obj %s -o %t
; RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | \
; RUN:   FileCheck %s --implicit-check-not=TEXPANDS --implicit-check-not=TCI
; RUN: llc -mtriple=linx64v5-unknown-linux-musl -mattr=+relax -O2 \
; RUN:   -enable-all-vector-as-tilereg=true -verify-machineinstrs \
; RUN:   -stop-after=linxv5-tile-definedness %s -o /dev/null
;
; An undef PHI input must publish a real packed FP4 Tile. Scalar broadcast
; does not accept FP4, including when the runtime chooses the defined input.
; Check the encoded zero load, backing type, layout and downstream store.

target triple = "linx64v5-unknown-linux-musl"

; CHECK-LABEL: <e2m1x2_m32>:
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR ND2M32.normal, Null
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR ND2M32.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e2m1x2

define void @e2m1x2_m32(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32, Null\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 11, i64 64)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e2m1x2\0AB.DATR M322ND, Null\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 64)
  ret void
}

; CHECK-LABEL: <e2m1x2_m16>:
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR ND2M16.normal, Null
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR ND2M16.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e2m1x2

define void @e2m1x2_m16(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M16, Null\0AB.DIM zero, 256, ->lb0\0AB.DIM zero, 16, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 11, i64 128)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e2m1x2\0AB.DATR M162ND, Null\0AB.DIM zero, 256, ->lb0\0AB.DIM zero, 16, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 128)
  ret void
}

; CHECK-LABEL: <e2m1x2_row>:
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR NORM.normal, Zero
; CHECK: BSTART.TLOAD e2m1x2
; CHECK-NEXT: B.DATR NORM.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e2m1x2

define void @e2m1x2_row(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR NORM, Zero\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 11, i64 64)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e2m1x2\0AB.DATR NORM, Zero\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 64)
  ret void
}

; CHECK-LABEL: <e1m2x2_m32>:
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR ND2M32.normal, Null
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR ND2M32.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e1m2x2

define void @e1m2x2_m32(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M32, Null\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 12, i64 64)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e1m2x2\0AB.DATR M322ND, Null\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 64)
  ret void
}

; CHECK-LABEL: <e1m2x2_m16>:
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR ND2M16.normal, Null
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR ND2M16.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e1m2x2

define void @e1m2x2_m16(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR ND2M16, Null\0AB.DIM zero, 256, ->lb0\0AB.DIM zero, 16, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 12, i64 128)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e1m2x2\0AB.DATR M162ND, Null\0AB.DIM zero, 256, ->lb0\0AB.DIM zero, 16, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 128)
  ret void
}

; CHECK-LABEL: <e1m2x2_row>:
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR NORM.normal, Zero
; CHECK: BSTART.TLOAD e1m2x2
; CHECK-NEXT: B.DATR NORM.normal, Zero
; CHECK: ->t<2KB>
; CHECK: BSTART.TSTORE e1m2x2

define void @e1m2x2_row(ptr %in, ptr %out, i64 %condition) #0 {
entry:
  %enabled = icmp ne i64 %condition, 0
  br i1 %enabled, label %load, label %merge
load:
  %value = call <512 x i32> asm sideeffect "BSTART.TLSU TLOAD, ${3:D}\0AB.DATR NORM, Zero\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT mask=1111, last, ->$0<${2:Z}>\0AB.IOR [$1,$4], []\0A", "=@2Tr,r,i,i,r,~{memory}"(ptr %in, i32 5, i32 12, i64 64)
  br label %merge
merge:
  %tile = phi <512 x i32> [undef, %entry], [%value, %load]
  call void asm sideeffect "BSTART.TLSU TSTORE, e1m2x2\0AB.DATR NORM, Zero\0AB.DIM zero, 128, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.IOT $0, mask=1111, last\0AB.IOR [$1,$2], []\0A", "@2Tr,r,r,~{memory}"(<512 x i32> %tile, ptr %out, i64 64)
  ret void
}
attributes #0 = { "linx-runtime-intra-abi" }
