# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s --check-prefix=DIS

# ENC: hl.qmt{{.*}}a0, {{.*}}->a2{{.*}}encoding: [0x0e,0x00,0x7d,0x02,0x01,0x00]
# ENC: hl.qmt.i{{.*}}a0, a1, {{.*}}->a2{{.*}}encoding: [0x0e,0x00,0x7d,0x02,0x31,0x10]
# ENC: hl.qmt.es{{.*}}a0, {{.*}}->zero{{.*}}encoding: [0x0e,0x00,0x7d,0x00,0x01,0x0a]
# ENC: hl.qmt.es{{.*}}a0, a1, {{.*}}->a2{{.*}}encoding: [0x0e,0x00,0x7d,0x02,0x31,0x0a]
# ENC: hl.qmt.ies{{.*}}a0, a1, {{.*}}->a2{{.*}}encoding: [0x0e,0x00,0x7d,0x02,0x31,0x1a]
# ENC: hl.qpush{{.*}}a0, a1, {{.*}}->a2{{.*}}encoding: [0x0e,0x00,0x7d,0x12,0x31,0x00]
# ENC: hl.qpush.her{{.*}}a0, a1, {{.*}}->zero{{.*}}encoding: [0x0e,0x00,0x7d,0x10,0x31,0x0e]
# ENC: hl.qpop{{.*}}a0, {{.*}}->a2, a3{{.*}}encoding: [0x0e,0x28,0x7d,0x22,0x01,0x00]
# ENC: hl.qpop.er{{.*}}a0, {{.*}}->zero, a3{{.*}}encoding: [0x0e,0x28,0x7d,0x20,0x01,0x06]
# ENC: hl.qpop{{.*}}a0, {{.*}}->a2, zero{{.*}}encoding: [0x0e,0x00,0x7d,0x22,0x01,0x00]

# DIS: hl.qmt{{.*}}a0, {{.*}}->a2
# DIS: hl.qmt.i{{.*}}a0, a1, {{.*}}->a2
# DIS: hl.qmt.es{{.*}}a0, {{.*}}->zero
# DIS: hl.qmt.es{{.*}}a0, a1, {{.*}}->a2
# DIS: hl.qmt.ies{{.*}}a0, a1, {{.*}}->a2
# DIS: hl.qpush{{.*}}a0, a1, {{.*}}->a2
# DIS: hl.qpush.her{{.*}}a0, a1, {{.*}}->zero
# DIS: hl.qpop{{.*}}a0, {{.*}}->a2, a3
# DIS: hl.qpop.er{{.*}}a0, {{.*}}->zero, a3
# DIS: hl.qpop{{.*}}a0, {{.*}}->a2, zero

hl.qmt a0, ->a2
hl.qmt.i a0, a1, ->a2
hl.qmt.es a0, ->zero
hl.qmt.es a0, a1, ->a2
hl.qmt.ies a0, a1, ->a2
hl.qpush a0, a1, ->a2
hl.qpush.her a0, a1, ->zero
hl.qpop a0, ->a2, a3
hl.qpop.er a0, ->zero, a3
hl.qpop a0, ->a2, zero
