// RUN: %clang_cc1 -triple linx64v5 -O0 -Wno-unknown-pragmas -verify %s
// RUN: %clang_cc1 -triple linx64v5 -O2 -Wno-unknown-pragmas -verify %s
// RUN: %clang_cc1 -triple linx64v5 -x c++ -Wno-unknown-pragmas -verify %s
void retired(int *p) {
#pragma pto element for // expected-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
#pragma linx elementwise // expected-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
  _Pragma("pto element for") // expected-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
}

__attribute__((annotate("pto.element.view:v1;dtype=u32"))) // expected-error {{Linx typed element views have been removed}}
void old_view(void);
