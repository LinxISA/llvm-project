// RUN: %clang_cc1 -triple linx64v5 -O0 -Wno-unknown-pragmas -Werror=implicit-function-declaration -verify=common,c %s
// RUN: %clang_cc1 -triple linx64v5 -O2 -Werror=implicit-function-declaration -Wno-unknown-pragmas -verify=common,c %s
// RUN: %clang_cc1 -triple linx64v5 -x c++ -Wno-unknown-pragmas -verify=common,cxx %s
void retired(int *p) {
#pragma pto element for // common-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
#pragma linx elementwise // common-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
  _Pragma("pto element for") // common-error {{Linx element-for/element-if support has been removed}}
  for (int i = 0; i < 32; ++i) p[i]++;
}

__attribute__((annotate("pto.element.view:v1;dtype=u32"))) // common-error {{Linx typed element views have been removed}}
void old_view(void);

void old_builtin(void) {
  ew_tadd_masked(); // c-error {{call to undeclared function 'ew_tadd_masked'}} cxx-error {{use of undeclared identifier 'ew_tadd_masked'}}
  ew_tsub_masked(); // c-error {{call to undeclared function 'ew_tsub_masked'}} cxx-error {{use of undeclared identifier 'ew_tsub_masked'}}
  ew_tlea(); // c-error {{call to undeclared function 'ew_tlea'}} cxx-error {{use of undeclared identifier 'ew_tlea'}}
  ew_mgather_masked(); // c-error {{call to undeclared function 'ew_mgather_masked'}} cxx-error {{use of undeclared identifier 'ew_mgather_masked'}}
  ew_mscatter_masked(); // c-error {{call to undeclared function 'ew_mscatter_masked'}} cxx-error {{use of undeclared identifier 'ew_mscatter_masked'}}
  ew_mgather_add(); // c-error {{call to undeclared function 'ew_mgather_add'}} cxx-error {{use of undeclared identifier 'ew_mgather_add'}}
  ew_mscatter_add(); // c-error {{call to undeclared function 'ew_mscatter_add'}} cxx-error {{use of undeclared identifier 'ew_mscatter_add'}}
  ew_mscatter_add_predicate(); // c-error {{call to undeclared function 'ew_mscatter_add_predicate'}} cxx-error {{use of undeclared identifier 'ew_mscatter_add_predicate'}}
  ew_mgather_masked_range(); // c-error {{call to undeclared function 'ew_mgather_masked_range'}} cxx-error {{use of undeclared identifier 'ew_mgather_masked_range'}}
  ew_mscatter_masked_range(); // c-error {{call to undeclared function 'ew_mscatter_masked_range'}} cxx-error {{use of undeclared identifier 'ew_mscatter_masked_range'}}
  ew_mgather_add_range(); // c-error {{call to undeclared function 'ew_mgather_add_range'}} cxx-error {{use of undeclared identifier 'ew_mgather_add_range'}}
  ew_mscatter_add_range(); // c-error {{call to undeclared function 'ew_mscatter_add_range'}} cxx-error {{use of undeclared identifier 'ew_mscatter_add_range'}}
  ew_mscatter_add_predicate_range(); // c-error {{call to undeclared function 'ew_mscatter_add_predicate_range'}} cxx-error {{use of undeclared identifier 'ew_mscatter_add_predicate_range'}}
}

#if __has_builtin(ew_tadd_masked)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_tsub_masked)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_tlea)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mgather_masked)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_masked)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mgather_add)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_add)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_add_predicate)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mgather_masked_range)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_masked_range)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mgather_add_range)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_add_range)
#error retired builtin remains registered
#endif

#if __has_builtin(ew_mscatter_add_predicate_range)
#error retired builtin remains registered
#endif
