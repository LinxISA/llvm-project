# RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t.direct.o
# RUN: llvm-mc -triple=linx64v5 -filetype=asm %s -o %t.s
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t.s -o %t.roundtrip.o
# RUN: llvm-objcopy --dump-section=.text=%t.direct.text %t.direct.o
# RUN: llvm-objcopy --dump-section=.text=%t.roundtrip.text %t.roundtrip.o
# RUN: cmp %t.direct.text %t.roundtrip.text
# RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.direct.o | FileCheck %s

# Direct binders keep their mask, including mixed masks in the same stream.
BSTART.TEPL TADD, U32
B.IOT mask=1000, last, ->t<128B>
BSTOP
BSTART.TEPL TADD, U32
B.IOT mask=1111, last, ->t<128B>
BSTOP
B.IOS mask=1000, ->S0<128B>
B.IOS S0.reuse, mask=1111

# Other pseudos retain their native all-PE defaults.
VPAR target, <M: 1, N: 1, K: 1, MR> T#1, T#2, ->T<128B>
target:

# CHECK: B.IOT mask=1000, last, ->t<128B>
# CHECK: B.IOT mask=1111, last, ->t<128B>
# CHECK: B.IOS mask=1000, ->S0<128B>
# CHECK: B.IOS S0.reuse, mask=1111
# CHECK: BSTART.VPAR
# CHECK: B.IOT{{.*}}mask=1111, last
