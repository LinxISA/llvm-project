// RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
// RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
// RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s --check-prefix=DIS
// RUN: llvm-readobj --sections --section-data %t.o | FileCheck %s --check-prefix=CORE4

.text
B.MASK 1
B.MASK 2
B.MASK 3
B.MASK 4
B.MASK 5
B.MASK 6
B.MASK 7
B.MASK 8
B.MASK 9
B.MASK 10
B.MASK 11
B.MASK 12
B.MASK 13
B.MASK 14
B.MASK 15
B.MASK 1, BCAST
B.MASK 15, BCAST

.pushsection .pto.core4,"",@progbits
// One 24-byte little-endian <BBBBIIIII> record. maskword contains the exact
// ordinary B.MASK 15 instruction word used above.
.byte 2, 0, 1, 2
.long 3, 0x000047a3, 32, 70, 0
.popsection

// ENC: B.MASK 1{{.*}}encoding: [0xa3,0x40,0x00,0x00]
// ENC: B.MASK 2{{.*}}encoding: [0x23,0x41,0x00,0x00]
// ENC: B.MASK 3{{.*}}encoding: [0xa3,0x41,0x00,0x00]
// ENC: B.MASK 4{{.*}}encoding: [0x23,0x42,0x00,0x00]
// ENC: B.MASK 5{{.*}}encoding: [0xa3,0x42,0x00,0x00]
// ENC: B.MASK 6{{.*}}encoding: [0x23,0x43,0x00,0x00]
// ENC: B.MASK 7{{.*}}encoding: [0xa3,0x43,0x00,0x00]
// ENC: B.MASK 8{{.*}}encoding: [0x23,0x44,0x00,0x00]
// ENC: B.MASK 9{{.*}}encoding: [0xa3,0x44,0x00,0x00]
// ENC: B.MASK 10{{.*}}encoding: [0x23,0x45,0x00,0x00]
// ENC: B.MASK 11{{.*}}encoding: [0xa3,0x45,0x00,0x00]
// ENC: B.MASK 12{{.*}}encoding: [0x23,0x46,0x00,0x00]
// ENC: B.MASK 13{{.*}}encoding: [0xa3,0x46,0x00,0x00]
// ENC: B.MASK 14{{.*}}encoding: [0x23,0x47,0x00,0x00]
// ENC: B.MASK 15{{.*}}encoding: [0xa3,0x47,0x00,0x00]
// ENC: B.MASK 1, BCAST{{.*}}encoding: [0xa3,0x48,0x00,0x00]
// ENC: B.MASK 15, BCAST{{.*}}encoding: [0xa3,0x4f,0x00,0x00]

// DIS: B.MASK 1
// DIS: B.MASK 2
// DIS: B.MASK 3
// DIS: B.MASK 4
// DIS: B.MASK 5
// DIS: B.MASK 6
// DIS: B.MASK 7
// DIS: B.MASK 8
// DIS: B.MASK 9
// DIS: B.MASK 10
// DIS: B.MASK 11
// DIS: B.MASK 12
// DIS: B.MASK 13
// DIS: B.MASK 14
// DIS: B.MASK 15
// DIS: B.MASK 1, BCAST
// DIS: B.MASK 15, BCAST

// CORE4: Name: .pto.core4
// CORE4-NEXT: Type: SHT_PROGBITS
// CORE4: Flags [ (0x0)
// CORE4: Size: 24
// CORE4: SectionData (
// CORE4-NEXT: 0000: 02000102 03000000 A3470000 20000000
// CORE4-NEXT: 0010: 46000000 00000000
