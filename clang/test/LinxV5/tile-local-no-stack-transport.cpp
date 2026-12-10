// RUN: %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -S -emit-llvm %s -o - \
// RUN:   | FileCheck %s \
// RUN:     --implicit-check-not=@llvm.linx.blk.tload \
// RUN:     --implicit-check-not=@llvm.linx.blk.tstore \
// RUN:     --implicit-check-not=alloca \
// RUN:     --implicit-check-not=!linx.tile.transport \
// RUN:     --implicit-check-not=llvm.memcpy \
// RUN:     --implicit-check-not='{{(load|store)( volatile)? <}}'

// Issue #212: Removing the legacy mid-end LinxV5TileCarrierTransportPass ensures
// non-always_inline TileOP wrappers and unrolled local Tile arrays (both CUBE
// and RowMajor) promote cleanly to SSA registers via standard CGSCC inlining,
// loop unrolling, and SROA with zero stack @llvm.linx.blk.tload/tstore or
// carrier vector load/store traffic anywhere in the function.

namespace pto {
enum class Location { Vec };
enum class BLayout { RowMajor, ColMajor, CubeM16, CubeM32, CubeN8 };

template <int Words> struct Carrier {
  using RegisterType = unsigned __attribute__((ext_vector_type(Words)));
  RegisterType Register;
};

template <Location, class T, int Rows, int Cols, BLayout Layout,
          int ValidRows = Rows, int ValidCols = Cols>
struct Tile {
  int row, col, reserved;
  Carrier<(Rows * Cols * sizeof(T) + 127) / 128 * 32> data_;
  auto &data() { return data_.Register; }
  const auto &data() const { return data_.Register; }
};
} // namespace pto

using CubeBF16 =
    pto::Tile<pto::Location::Vec, __blkc_bf16, 32, 2, pto::BLayout::CubeM32, 32, 1>;
using RowMajorU32 =
    pto::Tile<pto::Location::Vec, unsigned, 1, 64, pto::BLayout::RowMajor, 1, 64>;

// Plain inline (not always_inline) wrapper mirroring Linx-TileOP-API ops such as
// TADD / TMULS / TCVT.
template <typename TileT>
static void tile_op_wrapper(TileT &dst, const TileT &src) {
  auto v = src.data();
  asm volatile("" : "+Tr"(v));
  dst.data() = v;
}

// 1. Local CubeM32 Tiles passed by reference to a non-always_inline wrapper
// must promote completely to SSA registers with zero carrier memory round-trips.
// CHECK-LABEL: define {{.*}} @local_cube_wrapper_no_stack_transport(
// CHECK: entry:
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: ret void
extern "C" void local_cube_wrapper_no_stack_transport() {
  CubeBF16 a, b;
  asm volatile("" : "=Tr"(a.data()));
  tile_op_wrapper(b, a);
  asm volatile("" : : "Tr"(b.data()));
}

// 2. Local CubeM32 Tile arrays indexed by a fully-unrolled loop must promote
// to SSA registers after LoopUnroll + SROA with zero carrier memory round-trips.
// CHECK-LABEL: define {{.*}} @unrolled_local_cube_array_no_stack_transport(
// CHECK: entry:
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: ret void
extern "C" void unrolled_local_cube_array_no_stack_transport() {
  CubeBF16 acc[2];
#pragma clang loop unroll(full)
  for (int i = 0; i < 2; ++i)
    asm volatile("" : "=Tr"(acc[i].data()));
#pragma clang loop unroll(full)
  for (int step = 0; step < 3; ++step) {
#pragma clang loop unroll(full)
    for (int i = 0; i < 2; ++i)
      tile_op_wrapper(acc[i], acc[i]);
  }
#pragma clang loop unroll(full)
  for (int i = 0; i < 2; ++i)
    asm volatile("" : : "Tr"(acc[i].data()));
}

// 3. Local RowMajor Tiles passed to a non-always_inline wrapper must also
// promote cleanly to SSA registers with zero carrier memory round-trips.
// CHECK-LABEL: define {{.*}} @local_rowmajor_wrapper_no_stack_transport(
// CHECK: entry:
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: asm sideeffect
// CHECK-NEXT: ret void
extern "C" void local_rowmajor_wrapper_no_stack_transport() {
  RowMajorU32 a, b;
  asm volatile("" : "=Tr"(a.data()));
  tile_op_wrapper(b, a);
  asm volatile("" : : "Tr"(b.data()));
}
