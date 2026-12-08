// RUN: %clang_cc1 -triple linx64v5 -emit-llvm -o - %s | FileCheck %s --implicit-check-not='"linx-scalar-shareability"'
// RUN: %clang_cc1 -triple linx64v5 -O2 -emit-llvm -o - %s | FileCheck %s --check-prefixes=CHECK,OPT --implicit-check-not='"linx-scalar-shareability"'
unsigned long long read_count(const void *p) {
  // CHECK: call i64 @llvm.linx.scalar.load(ptr {{.*}}, i32 4, i32 1)
  return __builtin_linx_scalar_load(p, 4, 1);
}
void initialize(void *p, unsigned long long v) {
  // CHECK: call void @llvm.linx.scalar.store(ptr {{.*}}, i64 {{.*}}, i32 8, i32 1)
  __builtin_linx_scalar_store(p, v, 8, 1);
}
unsigned long long add(void *p, unsigned long long v) {
  // CHECK: call i64 @llvm.linx.scalar.atomic(ptr {{.*}}, i64 {{.*}}, i64 0, i32 8, i32 2, i32 3, i32 0)
  return __builtin_linx_scalar_atomic(p, v, 0, 8, 2, 3, 0);
}
// Ordinary and shared operations coexist in one function.
// CHECK-LABEL: define {{.*}}@mixed(
// CHECK: store i32 42,
// CHECK: call void @llvm.linx.scalar.store({{.*}}i64 42, i32 4, i32 1)
// CHECK: call i64 @llvm.linx.scalar.load({{.*}}i32 4, i32 2)
unsigned long long mixed(int *private_p, void *shared_p, const void *inter_p) {
  *private_p = 42;
  __builtin_linx_scalar_store(shared_p, 42, 4, 1);
  return __builtin_linx_scalar_load(inter_p, 4, 2);
}

static unsigned long long shared_read(const void *p) {
  return __builtin_linx_scalar_load(p, 4, 1);
}

// A scoped access survives ordinary inlining without imposing a function
// scope, a noinline restriction or a matching contract on the caller.
// OPT-LABEL: define {{.*}}@inline_scoped(
// OPT-NOT: call {{.*}}@shared_read
// OPT: call i64 @llvm.linx.scalar.load({{.*}}i32 4, i32 1)
// OPT-NEXT: ret i64
unsigned long long inline_scoped(const void *p) { return shared_read(p); }
