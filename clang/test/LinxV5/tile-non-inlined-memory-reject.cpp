// RUN: not %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -DTEST_LOAD -S -emit-llvm %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CHECK-LOAD
// RUN: not %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -DTEST_STORE -S -emit-llvm %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=CHECK-STORE
// RUN: %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -DTEST_PLAIN_VEC -S -emit-llvm %s -o - | FileCheck %s --check-prefix=CHECK-PLAIN
// RUN: %clang -target linx64v5 -mlxbc -O0 -mllvm -enable-all-vector-as-tilereg=true -DTEST_O0_LOCAL -S -emit-llvm %s -o - | FileCheck %s --check-prefix=CHECK-O0

// Issue #120 fail-closed contract: passing a Tile carrier by reference into a
// non-inlined function leaves a raw vector load/store feeding or fed by Tile
// inline asm, which drops Tile dtype/layout/valid-shape metadata. Reject both
// load and store paths at compile time instead of silently lowering to NORM/S32
// and failing at runtime, while still allowing ordinary >=128B vectors and -O0
// local Tile variables.

namespace pto {
enum class Location { Vec };
enum class BLayout { RowMajor, CubeM32 };

template <int Words> struct Carrier {
  using RegisterType = unsigned __attribute__((ext_vector_type(Words)));
  RegisterType Register;
};

template <Location, class T, int Rows, int Cols, BLayout Layout>
struct Tile {
  int row, col, reserved;
  Carrier<(Rows * Cols * sizeof(T) + 127) / 128 * 32> data_;
  auto &data() { return data_.Register; }
  const auto &data() const { return data_.Register; }
};
} // namespace pto

using CubeBF16 =
    pto::Tile<pto::Location::Vec, __blkc_bf16, 32, 2, pto::BLayout::CubeM32>;

#if defined(TEST_LOAD)
// CHECK-LOAD: error: {{.*}}non-inlined Tile carrier memory load is not supported
extern "C" __attribute__((noinline)) void load_non_inlined(const CubeBF16 &src) {
  auto v = src.data();
  asm volatile("" : : "Tr"(v));
}
#elif defined(TEST_STORE)
// CHECK-STORE: error: {{.*}}non-inlined Tile carrier memory store is not supported
extern "C" __attribute__((noinline)) void store_non_inlined(CubeBF16 &dst) {
  decltype(CubeBF16::data_)::RegisterType v;
  asm volatile("" : "=Tr"(v));
  dst.data() = v;
}
#elif defined(TEST_PLAIN_VEC)
using PlainVec = unsigned __attribute__((ext_vector_type(64)));
// CHECK-PLAIN-LABEL: define {{.*}} @plain_large_vector_copy(
// CHECK-PLAIN: load <64 x i32>
// CHECK-PLAIN: store <64 x i32>
extern "C" __attribute__((noinline)) void plain_large_vector_copy(PlainVec &dst,
                                                                  const PlainVec &src) {
  dst = src;
}
#elif defined(TEST_O0_LOCAL)
// The fail-closed check is enabled only at OptimizerLast for optimized
// pipelines (O0/optnone and direct llc inputs are not covered); this test
// verifies -O0 LLVM IR emission does not trigger a false positive.
// CHECK-O0-LABEL: define {{.*}} @o0_local_tile(
// CHECK-O0: asm sideeffect
extern "C" void o0_local_tile() {
  CubeBF16 a;
  asm volatile("" : "=Tr"(a.data()));
  asm volatile("" : : "Tr"(a.data()));
}
#endif
