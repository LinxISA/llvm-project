# RUN: split-file %s %t
# RUN: llvm-mc -triple=linx64v5 -filetype=obj %t/valid.s -o %t.o
# RUN: llvm-objdump -d --disassembler-options=no-tile-macros %t.o | FileCheck %s
# RUN: not llvm-mc -triple=linx64v5 %t/reserved.s 2>&1 | FileCheck %s --check-prefix=ERR

# CHECK: c8411181 {{.*}}BSTART.MGATHER
# CHECK-NEXT: {{.*}}B.IOT{{.*}}t#1, mask=1111, last
# CHECK-NEXT: {{.*}}B.IOR
# CHECK-NEXT: {{.*}}c8411181 {{.*}}BSTART.MGATHER
# CHECK-NEXT: {{.*}}B.IOT{{.*}}t#1, t#2, mask=1111, last
# CHECK-NEXT: {{.*}}B.IOR
# CHECK-NEXT: {{.*}}c8511181 {{.*}}BSTART.MSCATTER
# CHECK-NEXT: {{.*}}B.IOT{{.*}}t#1, t#2, mask=1111, last
# CHECK-NEXT: {{.*}}B.IOR
# CHECK-NEXT: {{.*}}c8511181 {{.*}}BSTART.MSCATTER
# CHECK-NEXT: {{.*}}B.IOT{{.*}}t#1, t#2, mask=1111
# CHECK-NEXT: {{.*}}B.IOT{{.*}}t#3, mask=1111, last
# CHECK-NEXT: {{.*}}B.IOR
# ERR-COUNT-2: error: reserved TLSU function
# ERR-COUNT-2: error: Match Instruction Error!
#--- valid.s
BSTART.MGATHER U32
B.IOT t#1, mask=1111, last, ->t<128B>
B.IOR [a0], []
BSTART.MGATHER U32
B.IOT t#1, t#2, mask=1111, last, ->t<128B>
B.IOR [a0], []
BSTART.MSCATTER U32
B.IOT t#1, t#2, mask=1111, last
B.IOR [a0], []
BSTART.MSCATTER U32
B.IOT t#1, t#2, mask=1111
B.IOT t#3, mask=1111, last
B.IOR [a0], []
#--- reserved.s
BSTART.TLSU 6, U32
BSTART.TLSU 7, U32
BSTART.MGATHER.MASK U32
BSTART.MSCATTER.MASK U32
