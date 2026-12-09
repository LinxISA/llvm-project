# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -show-encoding %s > %t.roundtrip.s
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.o
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.roundtrip.s -o %t.roundtrip.o
# RUN: clang --target=linx64v5 -c %s -o %t.ias.o
# RUN: llvm-objcopy --only-section=.text -O binary %t.o %t.bin
# RUN: llvm-objcopy --only-section=.text -O binary %t.roundtrip.o %t.roundtrip.bin
# RUN: llvm-objcopy --only-section=.text -O binary %t.ias.o %t.ias.bin
# RUN: cmp %t.bin %t.roundtrip.bin
# RUN: cmp %t.bin %t.ias.bin
# RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.o | FileCheck %s --check-prefix=DIS

# PTO f0a876e B.IOT: dual-source Func=2/3/4/7 is last/last,
# reuse/last, reuse/reuse, last/reuse. Single-source last-use sets bit26.
# B.IOS source last-use also sets bit26; a destination reserves that bit.
B.IOT t#1.reuse, last
# ENC: encoding: [0x13,0x50,0x08,0x00]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1, last
# ENC: encoding: [0x13,0x50,0x08,0x04]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1, u#1, last
# ENC: encoding: [0x13,0x20,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}u#1,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1.reuse, u#1, last
# ENC: encoding: [0x13,0x30,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}u#1,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1.reuse, u#1.reuse, last
# ENC: encoding: [0x13,0x40,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}u#1.reuse,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1, u#1.reuse, last
# ENC: encoding: [0x13,0x70,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}u#1.reuse,{{[ \t]*}}{{[ \t]*}}last
B.IOT t#1.reuse, last, ->t<128B>
# ENC: encoding: [0x13,0xd0,0x08,0x00]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOT t#1, last, ->t<128B>
# ENC: encoding: [0x13,0xd0,0x08,0x04]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOT t#1, u#1, last, ->t<128B>
# ENC: encoding: [0x13,0xa0,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}u#1,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOT t#1.reuse, u#1, last, ->t<128B>
# ENC: encoding: [0x13,0xb0,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}u#1,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOT t#1.reuse, u#1.reuse, last, ->t<128B>
# ENC: encoding: [0x13,0xc0,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1.reuse,{{[ \t]*}}u#1.reuse,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOT t#1, u#1.reuse, last, ->t<128B>
# ENC: encoding: [0x13,0xf0,0x08,0x40]
# DIS: B.IOT{{[ \t]+}}t#1,{{[ \t]*}}u#1.reuse,{{[ \t]*}}->t<128B>,{{[ \t]*}}last
B.IOS S3.reuse
# ENC: encoding: [0x13,0x10,0x30,0x00]
# DIS: B.IOS{{[ \t]+}}S3.reuse
B.IOS S3
# ENC: encoding: [0x13,0x10,0x30,0x04]
# DIS: B.IOS{{[ \t]+}}S3
B.IOS ->S3<128B>
# ENC: encoding: [0x13,0x90,0x30,0x00]
# DIS: B.IOS{{[ \t]+}}{{[ \t]*}}->S3<128B>
B.IOT last, ->t<64KB>
# ENC: encoding: [0x13,0x60,0x0d,0x00]
# DIS: B.IOT{{.*}}->t<64KB>
B.IOS ->S3<256KB>
# ENC: encoding: [0x13,0x10,0x36,0x00]
# DIS: B.IOS{{.*}}->S3<256KB>
