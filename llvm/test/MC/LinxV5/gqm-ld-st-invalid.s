# RUN: not llvm-mc -triple=linx64v5 -show-encoding %s 2>&1 | FileCheck %s

# A GQM element contains exactly two or eight words.  Equal endpoints select
# one word, and every other non-2/non-8 ring distance is rejected.
# CHECK: error:
hl.gqm.st [a0], [a0 ~ a0], ->a1
# CHECK: error:
hl.gqm.st [a0], [a0 ~ a2], ->a1
# CHECK: error:
hl.gqm.st [a0], [a0 ~ a6], ->a1
# CHECK: error:
hl.gqm.st [a0], [a0 ~ s0], ->a1
# CHECK: error:
hl.gqm.st [a0], [x3 ~ a1], ->a1

# The payload range endpoints are absolute R2..R23 GPRs.
# CHECK: error:
hl.gqm.st [a0], [zero ~ a1], ->a1
# CHECK: error:
hl.gqm.st [a0], [sp ~ a2], ->a1
# CHECK: error:
hl.gqm.st [a0], [t#1 ~ t#2], ->a1
# CHECK: error:
hl.gqm.st [a0], [u#1 ~ u#2], ->a1

# Queue addresses use source Reg5 spellings. Output-only and grouped output
# aliases do not silently select the same five-bit encodings.
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.ld [t], ->a0, a1
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.ld [u], ->a0, a1
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.st [tx2], [a0 ~ a1], ->a1
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.st [ux2], [a0 ~ a1], ->a1
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.ld [tp], ->a0, a1
# CHECK: error: GQM source must use an absolute, T#1..T#4, or U#1..U#4 Reg5 selector
hl.gqm.ld [t0], ->a0, a1

# Register modifiers are not alternate Reg5 spellings.  GQM consumes the
# complete five-bit selector and does not assign SrcRType modifiers.
# CHECK: error: GQM Reg5 operands do not accept modifiers
hl.gqm.ld [t#1.bad], ->a0, a1
# CHECK: error: GQM range registers do not accept modifiers
hl.gqm.st [a0], [a0.bad ~ a1], ->a1
# CHECK: error: GQM Reg5 operands do not accept modifiers
hl.gqm.st [a0], [a0 ~ a1], ->t.bad

# GQM destinations use absolute registers, t#1..t#4, u#1..u#2, and the
# output aliases u/t for encodings 30/31. Source-style u#3/u#4 and grouped
# output aliases are not alternate destination spellings.
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.ld [a0], ->u#3, a1
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.ld [a0], ->u#4, a1
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.ld [a0], ->tx2, a1
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.ld [a0], ->ux2, a1
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.ld [a0], ->a1, u#3
# CHECK: error: GQM destination must use an assigned Reg5 selector
hl.gqm.st [a0], [a0 ~ a1], ->u#4

# Brackets, inclusive-range punctuation and destination arrows are mandatory.
# CHECK: error:
hl.gqm.st a0, [a0 ~ a1], ->a1
# CHECK: error:
hl.gqm.st [a0], a0 ~ a1, ->a1
# CHECK: error:
hl.gqm.st [a0], [a0, a1], ->a1
# CHECK: error:
hl.gqm.st [a0], [a0 ~ a1], a1
# CHECK: error:
hl.gqm.st [a0], [a0 ~ a1], ->a1, a2
# CHECK: error:
hl.gqm.ld a0, ->a1, a2
# CHECK: error:
hl.gqm.ld [a0], a1, a2
# CHECK: error:
hl.gqm.ld [a0], ->a1
# CHECK: error:
hl.gqm.ld [a0], ->a1, a2, a3
# CHECK: error:
hl.gqm.ld [a0], ->a1, ->a2

# Commas are structural. Missing, repeated and trailing separators must not be
# accepted as alternate spellings.
# CHECK: error: expected ',' after GQM queue address
hl.gqm.st [a0] [a0 ~ a1], ->a1
# CHECK: error: expected '[' before GQM source range
hl.gqm.st [a0],, [a0 ~ a1], ->a1
# CHECK: error: expected ',' after GQM source range
hl.gqm.st [a0], [a0 ~ a1] ->a1
# CHECK: error: expected '->' before GQM destination
hl.gqm.st [a0], [a0 ~ a1],, ->a1
# CHECK: error: unexpected token after GQM operands
hl.gqm.st [a0], [a0 ~ a1], ->a1,
# CHECK: error: expected ',' after GQM queue address
hl.gqm.ld [a0] ->a1, a2
# CHECK: error: expected '->' before GQM destination
hl.gqm.ld [a0],, ->a1, a2
# CHECK: error: expected ',' between GQM destinations
hl.gqm.ld [a0], ->a1 a2
# CHECK: error: expected Reg5 GQM destination
hl.gqm.ld [a0], ->a1,, a2
# CHECK: error: unexpected token after GQM operands
hl.gqm.ld [a0], ->a1, a2,

# CHECK: error:
hl.gqm.ld.aq [a0], ->a1, a2
# CHECK: error:
hl.gqm.st.rl [a0], [a0 ~ a1], ->a1
# CHECK: error:
hl.gqm.ld.inter [a0], ->a1, a2
# CHECK: error:
hl.gqm.st.private [a0], [a0 ~ a1], ->a1
# CHECK: error:
hl.gqm.st16 [a0], [a0 ~ a1], ->a1
# CHECK: error:
hl.gqm.st64 [a0], [a0 ~ a7], ->a1
# CHECK: error:
__hl.gqm.st16 [a0], [a0 ~ a1], ->a1
# CHECK: error:
__hl.gqm.st64 [a0], [a0 ~ a7], ->a1
# CHECK: error:
__hl.gqm.st [a0], [a0 ~ a1], ->a1
# CHECK: error:
__hl.gqm.ld [a0], ->a1, a2

# All former queue mnemonics and flag suffixes are retired assembler errors.
# CHECK: error:
hl.qmt a0, a1, ->a2
# CHECK: error:
hl.qmt.i a0, a1, ->a2
# CHECK: error:
hl.qmt.s a0, a1, ->a2
# CHECK: error:
hl.qmt.r a0, a1, ->a2
# CHECK: error:
hl.qmt.e a0, a1, ->a2
# CHECK: error:
hl.qmt.is a0, a1, ->a2
# CHECK: error:
hl.qmt.ir a0, a1, ->a2
# CHECK: error:
hl.qmt.ie a0, a1, ->a2
# CHECK: error:
hl.qmt.es a0, a1, ->a2
# CHECK: error:
hl.qmt.er a0, a1, ->a2
# CHECK: error:
hl.qmt.ies a0, a1, ->a2
# CHECK: error:
hl.qmt.ier a0, a1, ->a2
# CHECK: error:
hl.qpush a0, a1, ->a2
# CHECK: error:
hl.qpush.h a0, a1, ->a2
# CHECK: error:
hl.qpush.r a0, a1, ->a2
# CHECK: error:
hl.qpush.e a0, a1, ->a2
# CHECK: error:
hl.qpush.he a0, a1, ->a2
# CHECK: error:
hl.qpush.hr a0, a1, ->a2
# CHECK: error:
hl.qpush.er a0, a1, ->a2
# CHECK: error:
hl.qpush.her a0, a1, ->a2
# CHECK: error:
hl.qpop a0, ->a1, a2
# CHECK: error:
hl.qpop.r a0, ->a1, a2
# CHECK: error:
hl.qpop.e a0, ->a1, a2
# CHECK: error:
hl.qpop.er a0, ->a1, a2
