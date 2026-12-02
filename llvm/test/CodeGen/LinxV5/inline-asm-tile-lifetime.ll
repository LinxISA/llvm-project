; RUN: llc -mtriple=linx64v5 -mcpu=janus -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false %s -o - | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false -filetype=obj %s -o %t
; RUN: llvm-objdump --disassembler-options=no-tile-macros -d --no-show-raw-insn %t | FileCheck %s
; RUN: llc -mtriple=linx64v5 -mcpu=janus -enable-all-vector-as-tilereg=true -linxv5-enable-clock-hand-opt=false -linxv5-enable-generic-element=true %s -o - | FileCheck %s --check-prefix=OFF

; OFF-LABEL: shared_live_then_dead
; OFF: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; OFF: B.IOS{{[ \t]+}}S0.reuse, mask=1111

; CHECK-LABEL: shared_live_then_dead
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: B.IOS{{[ \t]+}}S0, mask=1111
define void @shared_live_then_dead() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "B.IOS ${0:S}, mask=1111", "@2Sr"(i64 %shared)
  call void asm sideeffect "B.IOS ${0:S}, mask=1111", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: shared_same_bundle
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
define void @shared_same_bundle() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "B.IOS ${0:S}, mask=1111\0AB.IOS ${0:S}, mask=1111", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: shared_explicit_retain
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
define void @shared_explicit_retain() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "B.IOS ${0:R}, mask=1111", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: shared_partial
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=0001
define void @shared_partial() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "B.IOS ${0:S}, mask=0001", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: shared_associated_load
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
define void @shared_associated_load() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "BSTART.TLSU TLOAD, FP32\0AB.IOS ${0:S}, mask=1111", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: shared_unknown_template
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
define void @shared_unknown_template() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect "B.IOS ${0:S}, mask=1111\0A# unknown instruction", "@2Sr"(i64 %shared)
  ret void
}

; CHECK-LABEL: local_live_then_dead
; CHECK: B.IOT{{[ \t]+}}{{[tumn]}}#{{[0-9]+}}.reuse, mask=1111, last
; CHECK: B.IOT{{[ \t]+}}{{[tumn]}}#{{[0-9]+}}, mask=1111, last
define void @local_live_then_dead() {
  %tile = call <16 x double> asm sideeffect "BSTART.TEPL 102, FP64\0AB.DATR NORM, RNONE\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 4, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOT mask=1111, last, ->$0<${1:Z}>", "=@2Tr,i"(i64 1)
  call void asm sideeffect "B.IOT $0, mask=1111, last", "@2Tr"(<16 x double> %tile)
  call void asm sideeffect "B.IOT $0, mask=1111, last", "@2Tr"(<16 x double> %tile)
  ret void
}

; CHECK-LABEL: shared_constant_pe_mask
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: B.IOS{{[ \t]+}}S0, mask=1111
define void @shared_constant_pe_mask() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  call void asm sideeffect ".if ${1:c} == 1\0AB.IOS ${0:S}, mask=0001\0A.elseif ${1:c} == 14\0AB.IOS ${0:S}, mask=1110\0A.elseif ${1:c} == 15\0AB.IOS ${0:S}, mask=1111\0A.endif\0A", "@2Sr,i"(i64 %shared, i32 15)
  call void asm sideeffect ".if ${1:c} == 1\0AB.IOS ${0:S}, mask=0001\0A.elseif ${1:c} == 14\0AB.IOS ${0:S}, mask=1110\0A.elseif ${1:c} == 15\0AB.IOS ${0:S}, mask=1111\0A.endif\0A", "@2Sr,i"(i64 %shared, i32 15)
  ret void
}

; CHECK-LABEL: shared_broadcast_twice
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: B.IOS{{[ \t]+}}S0, mask=1111
define void @shared_broadcast_twice() {
  %shared = call i64 asm sideeffect "B.IOS mask=1111, ->${0:S}<128B>", "=@2Sr"()
  %first = call <32 x float> asm sideeffect "BSTART.TLSU TMOV.S2L.BROADCAST, FP32\0A.if ${2:c} == 15\0AB.IOS ${1:S}, mask=1111\0A.endif\0A.if ${2:c} == 15\0AB.IOT mask=1111, last, ->$0<${3:Z}>\0A.endif", "=@2Tr,@2Sr,i,i,~{memory}"(i64 %shared, i64 15, i64 1)
  %last = call <32 x float> asm sideeffect "BSTART.TLSU TMOV.S2L.BROADCAST, FP32\0A.if ${2:c} == 15\0AB.IOS ${1:S}, mask=1111\0A.endif\0A.if ${2:c} == 15\0AB.IOT mask=1111, last, ->$0<${3:Z}>\0A.endif", "=@2Tr,@2Sr,i,i,~{memory}"(i64 %shared, i64 15, i64 1)
  ret void
}

; CHECK-LABEL: shared_single_pe_publish
; CHECK: B.IOS{{[ \t]+}}mask=0001, ->S0<128B>
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: B.IOS{{[ \t]+}}S0, mask=1111
define void @shared_single_pe_publish() {
  %local = call <32 x float> asm sideeffect "BSTART.TEPL 102, FP32\0AB.DATR NORM, RNONE\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 8, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOT mask=1111, last, ->$0<${1:Z}>", "=@2Tr,i"(i64 1)
  %shared = call i64 asm sideeffect "BSTART.TLSU TMOV.L2S.PUBLISH, FP32\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 8, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOS mask=0001, ->${0:S}<128B>\0AB.IOT $1, mask=0001, last", "=@2Sr,@2Tr,~{memory}"(<32 x float> %local)
  %first = call <32 x float> asm sideeffect "BSTART.TLSU TMOV.S2L.BROADCAST, FP32\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 8, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOS ${1:S}, mask=1111\0AB.IOT mask=1111, last, ->$0<${2:Z}>", "=@2Tr,@2Sr,i,~{memory}"(i64 %shared, i64 1)
  %last = call <32 x float> asm sideeffect "BSTART.TLSU TMOV.S2L.BROADCAST, FP32\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 8, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOS ${1:S}, mask=1111\0AB.IOT mask=1111, last, ->$0<${2:Z}>", "=@2Tr,@2Sr,i,~{memory}"(i64 %shared, i64 1)
  ret void
}

; Exercise the whole-parent TMOV_SHARED_ND_TO_CUBE template, including the
; conditional layout and PE bindings and register operands for the dimensions.
; CHECK-LABEL: shared_nd_to_cube_twice
; CHECK: B.IOS{{[ \t]+}}mask=0001, ->S0<512B>
; CHECK: BSTART.TMOV{{[ \t]+}}DTYPE_NONE
; CHECK: B.IOS{{[ \t]+}}S0.reuse, mask=1111
; CHECK: BSTART.TMOV{{[ \t]+}}DTYPE_NONE
; CHECK: B.IOS{{[ \t]+}}S0, mask=1111
define void @shared_nd_to_cube_twice() {
  %local = call <128 x float> asm sideeffect "BSTART.TEPL 102, FP32\0AB.DATR NORM, RNONE\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOT mask=1111, last, ->$0<${1:Z}>", "=@2Tr,i"(i64 3)
  %shared = call i64 asm sideeffect "BSTART.TMOV DTYPE_NONE\0AB.DIM zero, 4, ->lb0\0AB.DIM zero, 32, ->lb1\0AB.DIM zero, 4, ->lb2\0AB.IOS mask=0001, ->${0:S}<512B>\0AB.IOT $1, mask=0001, last", "=@2Sr,@2Tr,~{memory}"(<128 x float> %local)
  %first = call <128 x float> asm sideeffect "BSTART.TMOV DTYPE_NONE\0A.if ${2:c} == 21\0AB.DATR ND2M32, DTYPE_NONE, Zero\0A.else\0AB.DATR ND2M16, DTYPE_NONE, Zero\0A.endif\0AB.DIM $5, 0, ->lb0\0AB.DIM $6, 0, ->lb1\0A.if ${3:c} == 15\0AB.IOS ${1:S}, mask=1111\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0A.endif", "=@2Tr,@2Sr,i,i,i,r,r,~{memory}"(i64 %shared, i64 21, i64 15, i64 3, i64 4, i64 32)
  %last = call <128 x float> asm sideeffect "BSTART.TMOV DTYPE_NONE\0A.if ${2:c} == 21\0AB.DATR ND2M32, DTYPE_NONE, Zero\0A.else\0AB.DATR ND2M16, DTYPE_NONE, Zero\0A.endif\0AB.DIM $5, 0, ->lb0\0AB.DIM $6, 0, ->lb1\0A.if ${3:c} == 15\0AB.IOS ${1:S}, mask=1111\0AB.IOT mask=1111, last, ->$0<${4:Z}>\0A.endif", "=@2Tr,@2Sr,i,i,i,r,r,~{memory}"(i64 %shared, i64 21, i64 15, i64 3, i64 4, i64 32)
  ret void
}
