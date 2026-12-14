# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s --check-prefix=DIS

# PTO-SPEC #464 assigns three forms in the former QMT illegal slice.  ST
# derives its width and inclusive endpoint from the R2..R23 ring distance.

# ENC: hl.gqm.ld [a0], ->a1, a2
# ENC-SAME: encoding: [0x0e,0x00,0xfd,0x01,0x41,0x0c]
hl.gqm.ld [a0], ->a1, a2

# Exact three halfwords emitted by linx_gqm_ld.
# ENC: hl.gqm.ld [a0], ->a0, a1
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x01,0x31,0x0c]
hl.gqm.ld [a0], ->a0, a1

# Equal destinations preserve the architectural data-then-status write order.
# ENC: hl.gqm.ld [a0], ->a1, a1
# ENC-SAME: encoding: [0x0e,0x00,0xfd,0x01,0x31,0x0c]
hl.gqm.ld [a0], ->a1, a1

# The address and both destinations retain the complete Reg5 domains.
# ENC: hl.gqm.ld [t#1], ->u, t
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x0f,0xfc,0x0d]
hl.gqm.ld [t#1], ->u, t

# Reg5 destination encodings 24..29 are assigned non-writing destinations.
# ENC: hl.gqm.ld [zero], ->t#1, u#2
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x0c,0xd0,0x0d]
hl.gqm.ld [zero], ->t#1, u#2

# These are the exact three halfwords emitted by linx_gqm_st16b.
# ENC: hl.gqm.st [x0], [a0 ~ a1], ->a0
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x01,0x2a,0x1c]
hl.gqm.st [x0], [a0 ~ a1], ->a0

# These are the exact three halfwords emitted by linx_gqm_st64b.
# ENC: hl.gqm.st [x0], [a0 ~ a7], ->a0
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x01,0x2a,0x1e]
hl.gqm.st [x0], [a0 ~ a7], ->a0

# Both legal widths wrap from R23 back to R2.
# ENC: hl.gqm.st [u#4], [x3 ~ a0], ->t
# ENC-SAME: encoding: [0x0e,0x00,0xfd,0x8f,0x7f,0x1d]
hl.gqm.st [u#4], [x3 ~ a0], ->t

# ENC: hl.gqm.st [t#1], [x0 ~ a3], ->u
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x0f,0x4c,0x1f]
hl.gqm.st [t#1], [x0 ~ a3], ->u

# ENC: hl.gqm.st [zero], [a0 ~ a1], ->u#1
# ENC-SAME: encoding: [0x0e,0x00,0x7d,0x0e,0x20,0x1c]
hl.gqm.st [zero], [a0 ~ a1], ->u#1

# DIS: hl.gqm.ld [a0], ->a1, a2
# DIS-NEXT: hl.gqm.ld [a0], ->a0, a1
# DIS-NEXT: hl.gqm.ld [a0], ->a1, a1
# DIS-NEXT: hl.gqm.ld [t#1], ->u, t
# DIS-NEXT: hl.gqm.ld [zero], ->t#1, u#2
# DIS-NEXT: hl.gqm.st [x0], [a0 ~ a1], ->a0
# DIS-NEXT: hl.gqm.st [x0], [a0 ~ a7], ->a0
# DIS-NEXT: hl.gqm.st [u#4], [x3 ~ a0], ->t
# DIS-NEXT: hl.gqm.st [t#1], [x0 ~ a3], ->u
# DIS-NEXT: hl.gqm.st [zero], [a0 ~ a1], ->u#1
