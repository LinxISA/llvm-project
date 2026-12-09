// RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
// RUN: llvm-objdump -d %t | FileCheck %s --check-prefix=DIS
// RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC

// Source lifetime is independent from the B.IOT `last` sequence flag: a bare
// source is the last-use consumer for the participating PEs and `.reuse`
// retains the source vtag value. Every pre-change word stays retain/retain.

// ENC: encoding: [0x13,0xe0,0x09,0x00]
// DIS: B.IOT ->t<512B>, last
B.IOT last, ->t<512B>

// ENC: encoding: [0x13,0xe0,0x01,0x00]
// DIS: B.IOT ->t<512B>
B.IOT ->t<512B>

// One-source Func=101: bit 26 one is last-use, zero keeps the source.
// ENC: encoding: [0x13,0x50,0x00,0x04]
// DIS: B.IOT t#1
B.IOT t#1

// ENC: encoding: [0x13,0x50,0x00,0x00]
// DIS: B.IOT t#1.reuse
B.IOT t#1.reuse

// ENC: encoding: [0x13,0x50,0x08,0x05]
// DIS: B.IOT u#1, last
B.IOT u#1, last

// ENC: encoding: [0x13,0x50,0x08,0x01]
// DIS: B.IOT u#1.reuse, last
B.IOT u#1.reuse, last

// ENC: encoding: [0x93,0xd0,0x1c,0x06]
// DIS: B.IOT m#2, ->u<32KB>, last
B.IOT m#2, last, ->u<32KB>

// Destination forms carry the source after DstTile, mask, SizeCode and last
// in the MC operand list. Pin the reuse selection for every such shape.
// ENC: encoding: [0x93,0xd0,0x1c,0x02]
// DIS: B.IOT m#2.reuse, ->u<32KB>, last
B.IOT m#2.reuse, last, ->u<32KB>

// ENC: encoding: [0x93,0xd1,0x34,0x07]
// DIS: B.IOT n#4, ->n<32KB>
B.IOT n#4, ->n<32KB>

// Two-source Func 010/011/111/100 carry the four lifetime combinations.
// ENC: encoding: [0x13,0x20,0x00,0x40]
// DIS: B.IOT t#1, u#1
B.IOT t#1, u#1

// ENC: encoding: [0x13,0x30,0x00,0x40]
// DIS: B.IOT t#1.reuse, u#1
B.IOT t#1.reuse, u#1

// ENC: encoding: [0x13,0x70,0x00,0x40]
// DIS: B.IOT t#1, u#1.reuse
B.IOT t#1, u#1.reuse

// The historical two-source word is retain/retain and prints explicitly.
// ENC: encoding: [0x13,0x40,0x00,0x40]
// DIS: B.IOT t#1.reuse, u#1.reuse
B.IOT t#1.reuse, u#1.reuse

// ENC: encoding: [0x13,0x20,0x08,0x45]
// DIS: B.IOT u#1, u#2, last
B.IOT u#1, u#2, last

// ENC: encoding: [0x93,0xa0,0x1c,0x5a]
// DIS: B.IOT m#2, u#7, ->u<32KB>, last
B.IOT m#2, u#7, last, ->u<32KB>

// ENC: encoding: [0x93,0xb0,0x1c,0x5a]
// DIS: B.IOT m#2.reuse, u#7, ->u<32KB>, last
B.IOT m#2.reuse, u#7, last, ->u<32KB>

// ENC: encoding: [0x93,0xf0,0x1c,0x5a]
// DIS: B.IOT m#2, u#7.reuse, ->u<32KB>, last
B.IOT m#2, u#7.reuse, last, ->u<32KB>

// ENC: encoding: [0x93,0xc0,0x1c,0x5a]
// DIS: B.IOT m#2.reuse, u#7.reuse, ->u<32KB>, last
B.IOT m#2.reuse, u#7.reuse, last, ->u<32KB>

// ENC: encoding: [0x93,0xa1,0x34,0xc3]
// DIS: B.IOT n#4, n#1, ->n<32KB>
B.IOT n#4, n#1, ->n<32KB>

// Absolute physical Tile register spellings are emitted when a long-lived
// inline-asm Tile operand remains in Tile_ABS after register allocation. They
// carry the same six-bit source encoding as their output-stack counterparts.
// ENC: encoding: [0x13,0x50,0x00,0x04]
// DIS: B.IOT t#1
B.IOT tile_t1

// ENC: encoding: [0x13,0x50,0x08,0x05]
// DIS: B.IOT u#1, last
B.IOT tile_u1, last

// ENC: encoding: [0x93,0xd0,0x1c,0x06]
// DIS: B.IOT m#2, ->u<32KB>, last
B.IOT tile_m2, last, ->u<32KB>

// ENC: encoding: [0x93,0xa1,0x34,0xc3]
// DIS: B.IOT n#4, n#1, ->n<32KB>
B.IOT tile_n4, tile_n1, ->n<32KB>

// Absolute register spellings retain the same lifetime marker.
// ENC: encoding: [0x13,0x50,0x00,0x00]
// DIS: B.IOT t#1.reuse
B.IOT tile_t1.reuse

// Inline-asm templates may append `.reuse` to a compiler-printed reuse alias.
// Treat repeated suffixes idempotently and print one canonical marker.
// ENC: encoding: [0x13,0x50,0x00,0x00]
// DIS: B.IOT t#1.reuse
B.IOT t#1.reuse.reuse
