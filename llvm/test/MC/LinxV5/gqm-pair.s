# RUN: llvm-mc -triple=linx64v5 -mattr=+gqm-pair -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -mattr=+gqm-pair -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --mattr=+gqm-pair %t | FileCheck %s --check-prefix=DIS
# RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s --check-prefix=DISABLED

# ENC: hl.qpush{{.*}}[a0], a1, a2, {{.*}}->a3{{.*}}encoding: [0x0e,0x20,0xfd,0x12,0x31,0x00]
# ENC: hl.qpush.rl{{.*}}[a0], a1, a2, {{.*}}->a3{{.*}}encoding: [0x0e,0x20,0xfd,0x12,0x31,0x02]
# ENC: hl.qpop.aqrl{{.*}}[a0], {{.*}}->a3, a1, a2{{.*}}encoding: [0x0e,0x18,0xfd,0x22,0x41,0x06]
# ENC: hl.qpop.aqrl{{.*}}[x1], {{.*}}->x0, a6, a7{{.*}}encoding: [0x0e,0x40,0x7d,0xaa,0x9a,0x06]
# ENC: hl.qpop{{.*}}[a0], {{.*}}->a3, t, u{{.*}}encoding: [0x0e,0xf8,0xfd,0x22,0xe1,0x01]
# ENC: hl.qinit.rl{{.*}}[a0], a1, {{.*}}->a3{{.*}}encoding: [0x0e,0x00,0xfd,0x42,0x31,0x02]
# ENC: hl.qrmncnt.aq{{.*}}[a0], {{.*}}->a3, a1{{.*}}encoding: [0x0e,0x18,0xfd,0x52,0x01,0x04]
# ENC: hl.qrmncnt{{.*}}[a0], {{.*}}->a3, t{{.*}}encoding: [0x0e,0xf8,0xfd,0x52,0x01,0x00]
# ENC: hl.qpush.inter.rl{{.*}}[a0], a1, a2, {{.*}}->a3{{.*}}encoding: [0x1f,0x0a,0x0e,0x20,0xfd,0x12,0x31,0x02]
# ENC: hl.qpop.inter.aq{{.*}}[a0], {{.*}}->a3, a1, a2{{.*}}encoding: [0x1f,0x0a,0x0e,0x18,0xfd,0x22,0x41,0x04]
# ENC: hl.qinit.inter{{.*}}[a0], a1, {{.*}}->a3{{.*}}encoding: [0x1f,0x0a,0x0e,0x00,0xfd,0x42,0x31,0x00]
# ENC: hl.qrmncnt.inter.aqrl{{.*}}[a0], {{.*}}->a3, a1{{.*}}encoding: [0x1f,0x0a,0x0e,0x18,0xfd,0x52,0x01,0x06]

# DIS: hl.qpush{{.*}}[a0], a1, a2, {{.*}}->a3
# DIS: hl.qpush.rl{{.*}}[a0], a1, a2, {{.*}}->a3
# DIS: hl.qpop.aqrl{{.*}}[a0], {{.*}}->a3, a1, a2
# DIS: hl.qpop.aqrl{{.*}}[x1], {{.*}}->x0, a6, a7
# DIS: hl.qpop{{.*}}[a0], {{.*}}->a3, t, u
# DIS: hl.qinit.rl{{.*}}[a0], a1, {{.*}}->a3
# DIS: hl.qrmncnt.aq{{.*}}[a0], {{.*}}->a3, a1
# DIS: hl.qrmncnt{{.*}}[a0], {{.*}}->a3, t
# DIS: hl.qpush.inter.rl{{.*}}[a0], a1, a2, {{.*}}->a3
# DIS: hl.qpop.inter.aq{{.*}}[a0], {{.*}}->a3, a1, a2
# DIS: hl.qinit.inter{{.*}}[a0], a1, {{.*}}->a3
# DIS: hl.qrmncnt.inter.aqrl{{.*}}[a0], {{.*}}->a3, a1

# DISABLED-COUNT-12: <unknown>

hl.qpush [a0], a1, a2, ->a3
hl.qpush.rl [a0], a1, a2, ->a3
hl.qpop.aqrl [a0], ->a3, a1, a2
# Independent candidate word oracle: low=a6 is bits15:11, high=a7 is bits40:36.
hl.qpop.aqrl [x1], ->x0, a6, a7
hl.qpop [a0], ->a3, t, u
hl.qinit.rl [a0], a1, ->a3
hl.qrmncnt.aq [a0], ->a3, a1
hl.qrmncnt [a0], ->a3, t
hl.qpush.inter.rl [a0], a1, a2, ->a3
hl.qpop.inter.aq [a0], ->a3, a1, a2
hl.qinit.inter [a0], a1, ->a3
hl.qrmncnt.inter.aqrl [a0], ->a3, a1
