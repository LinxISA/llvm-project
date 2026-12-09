// RUN: llvm-mc -triple=linx64v5 -filetype=obj %s -o %t
// RUN: llvm-objdump -d %t | FileCheck %s --check-prefix=DIS --match-full-lines

// Issue #72: the disassembler contract is deterministic and uses canonical
// operands, while preserving the complete B.IOR/B.IOS/B.IOT/B.DIM schemas.

// CHECK: {{.*}}B.IOR{{.*}}[a0, a1, a2], ->a3{{.*}}
B.IOR [a0, a1, a2], ->a3

// CHECK: {{.*}}B.IOR{{.*}}[a0, a1], []{{.*}}
B.IOR [a0, a1], []

// CHECK: {{.*}}B.IOR{{.*}}[], ->a0{{.*}}
B.IOR [], ->a0

// CHECK: {{.*}}B.DIM{{.*}}a0, 12,{{.*}}->lb0{{.*}}
B.DIM a0, 12, ->lb0
// CHECK: {{.*}}B.DIM{{.*}}a1, 13,{{.*}}->lb1{{.*}}
B.DIM a1, 13, ->lb1
// CHECK: {{.*}}B.DIM{{.*}}a2, 14,{{.*}}->lb2{{.*}}
B.DIM a2, 14, ->lb2

// CHECK: {{.*}}B.IOS{{.*}}S0{{.*}}
B.IOS S0
// CHECK: {{.*}}B.IOS{{.*}}->S63<256KB>{{.*}}
B.IOS ->S63<256KB>

// CHECK: {{.*}}B.IOT{{.*}}{{.*}}->t<128B>{{.*, last}}
B.IOT last, ->t<128B>
// CHECK: {{.*}}B.IOT{{.*}}t#1, last{{.*}}
B.IOT t#1, last
// CHECK: {{.*}}B.IOT{{.*}}t#1, u#2, last{{.*}}
B.IOT t#1, u#2, last

// DIS: {{^[[:space:]]*0: 20310293[[:space:]]+B\.IOR[[:space:]]+\[a0, a1, a2\], ->a3$}}
// DIS: {{^[[:space:]]*4: 00310013[[:space:]]+B\.IOR[[:space:]]+\[a0, a1\], \[\]$}}
// DIS: {{^[[:space:]]*8: 00000113[[:space:]]+B\.IOR[[:space:]]+\[\], ->a0$}}
// DIS: {{^[[:space:]]*c: 00c10043[[:space:]]+B\.DIM[[:space:]]+a0, 12,[[:space:]]+->lb0$}}
// DIS: {{^[[:space:]]*10: 00d19043[[:space:]]+B\.DIM[[:space:]]+a1, 13,[[:space:]]+->lb1$}}
// DIS: {{^[[:space:]]*14: 00e22043[[:space:]]+B\.DIM[[:space:]]+a2, 14,[[:space:]]+->lb2$}}
// DIS: {{^[[:space:]]*18: 04001013[[:space:]]+B\.IOS[[:space:]]+S0$}}
// DIS: {{^[[:space:]]*1c: 03f61013[[:space:]]+B\.IOS[[:space:]]+->S63<256KB>$}}
// DIS: {{^[[:space:]]*20: 0008e013[[:space:]]+B\.IOT[[:space:]]+->t<128B>, last$}}
// DIS: {{^[[:space:]]*24: 04085013[[:space:]]+B\.IOT[[:space:]]+t#1, last$}}
// DIS: {{^[[:space:]]*28: 44082013[[:space:]]+B\.IOT[[:space:]]+t#1, u#2, last$}}

// A single object also exercises the raw-byte column with 16-, 32-, 48-, and
// 64-bit instructions. The B.IOS source and destination forms are included
// with the boundary masks and destination sizes required by Issue #72.
C.B.DIMI 8, ->lb0
B.IOS S0
B.IOS S63
B.IOS ->S0<128B>
B.IOS ->S63<8KB>
C.B.DIMI 8, ->lb1
hl.sb.pr a0, [a1, t#3.uw], ->u
v.lwi.local [to3, lc0<<2, 1024], ->vt.w

// DIS: {{^[[:space:]]*2c: 023c[[:space:]]+C\.B\.DIMI[[:space:]]+8,[[:space:]]+->lb0$}}
// DIS: {{^[[:space:]]*2e: 04001013[[:space:]]+B\.IOS[[:space:]]+S0$}}
// DIS: {{^[[:space:]]*32: 07f01013[[:space:]]+B\.IOS[[:space:]]+S63$}}
// DIS: {{^[[:space:]]*36: 00009013[[:space:]]+B\.IOS[[:space:]]+->S0<128B>$}}
// DIS: {{^[[:space:]]*3a: 03f39013[[:space:]]+B\.IOS[[:space:]]+->S63<8KB>$}}
// DIS: {{^[[:space:]]*3e: 423c[[:space:]]+C\.B\.DIMI[[:space:]]+8,[[:space:]]+->lb1$}}
// DIS: {{^[[:space:]]*40: f02e 8049 15a1[[:space:]]+hl\.sb\.pr[[:space:]]+a0, \[a1, t#3\.uw\],[[:space:]]+->u$}}
// DIS: {{^[[:space:]]*46: 0001527f 100da019[[:space:]]+v\.lwi\.local[[:space:]]+\[to3, lc0<<2, 1024\],[[:space:]]+->vt\.w$}}
