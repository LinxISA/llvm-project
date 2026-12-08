# RUN: llvm-mc -triple=linx64v5 -show-encoding %s | FileCheck %s --check-prefix=ENC
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
# RUN: llvm-objdump -d --no-show-raw-insn --disassembler-options=no-tile-macros %t | FileCheck %s --check-prefix=DIS

# SizeCode remains four bits. The former PEMode bits [11:9] are RES0.
B.IOT last, ->t<16KB>
B.IOT last, ->t<32KB>
B.IOT last, ->t<64KB>
B.IOS ->S0<64KB>
B.IOS ->S0<128KB>
B.IOS ->S0<256KB>

# A legacy all-PE B.IOT word has nonzero RES0 bits and must not decode.
.byte 0x13, 0xee, 0x09, 0x00

# ENC: B.IOT ->t<16KB>, last
# ENC: B.IOT ->t<32KB>, last
# ENC: B.IOT ->t<64KB>, last
# ENC: B.IOS ->S0<64KB>
# ENC: B.IOS ->S0<128KB>
# ENC: B.IOS ->S0<256KB>

# DIS: B.IOT ->t<16KB>, last
# DIS: B.IOT ->t<32KB>, last
# DIS: B.IOT ->t<64KB>, last
# DIS: B.IOS ->S0<64KB>
# DIS: B.IOS ->S0<128KB>
# DIS: B.IOS ->S0<256KB>
# DIS: <unknown>
