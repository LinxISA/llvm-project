; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-call-context -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-region-prepare -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-region-promote -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-predication -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-tile-legalize -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-generic-prepare -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-region-verify -disable-output %s 2>&1 | FileCheck %s --check-prefix=UNKNOWN
; RUN: not opt -mtriple=linx64v5 -passes=linx-v5-element-region -disable-output %s 2>&1 | FileCheck %s --check-prefix=PIPE
; RUN: not llc -mtriple=linx64v5 -linxv5-enable-generic-element %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=OPTION
; RUN: not llc -x mir -mtriple=linx64v5 -run-pass=linx-elementwise-mask %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=LEGACY
; UNKNOWN: unknown pass name
; PIPE: unknown pass name 'linx-v5-element-region'
; OPTION: Unknown command line argument '-linxv5-enable-generic-element'
; LEGACY: run-pass linx-elementwise-mask is not registered

define void @ordinary() { ret void }
