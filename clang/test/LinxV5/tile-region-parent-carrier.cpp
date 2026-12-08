// RUN: %clang -target linx64v5 -mlxbc -O0 -Xclang -disable-llvm-passes -S -emit-llvm %s -o - | FileCheck %s --check-prefix=META
// RUN: %clang -target linx64v5 -mlxbc -O2 -S -emit-llvm %s -o - | FileCheck %s
namespace pto {
enum class Location { Vec };
enum class BLayout { RowMajor, ColMajor, CubeM16, CubeM32 };
template<Location, class T, int R, int C, BLayout L, int VR, int VC>
struct Tile {
  int row, col;
  using V=unsigned __attribute__((ext_vector_type(R*C/2)));
  V carrier;
  __attribute__((always_inline)) V &data() { return carrier; }
};
namespace region {
template<class P, class S> struct SubTileView {
  P *parent;
  __attribute__((always_inline)) decltype(auto) data() { return parent->data(); }
};
template<class P, class S> struct ReductionPrefixView {
  P *parent;
  __attribute__((always_inline)) decltype(auto) data() const { return parent->data(); }
};
}}
using Parent=pto::Tile<pto::Location::Vec,unsigned short,32,128,pto::BLayout::CubeM32,32,128>;
using Sub=pto::Tile<pto::Location::Vec,unsigned short,32,2,pto::BLayout::CubeM32,32,1>;
using View=pto::region::SubTileView<Parent,Sub>;
using Prefix=pto::region::ReductionPrefixView<Parent,Sub>;
// META-LABEL: define {{.*}} @subview(
// META: load <2048 x i32>{{.*}}!linx.tile.transport
// CHECK-LABEL: define {{.*}} @subview(
// CHECK: @llvm.linx.blk.tload{{.*}}(i64 128, i64 32, i64 1, i64 26,
extern "C" void subview(View &v) { asm volatile("" : : "Tr"(v.data())); }
// META-LABEL: define {{.*}} @prefix(
// META: load <2048 x i32>{{.*}}!linx.tile.transport
// CHECK-LABEL: define {{.*}} @prefix(
// CHECK: @llvm.linx.blk.tload{{.*}}(i64 128, i64 32, i64 1, i64 26,
extern "C" void prefix(const Prefix &v) { asm volatile("" : : "Tr"(v.data())); }
// Copy the pointer wrapper, never the parent's Tile payload.
// CHECK-LABEL: define {{.*}} @copy_view(
// CHECK-NOT: @llvm.linx.blk
// CHECK: ret void
extern "C" void copy_view(View &d, const View &s) { d=s; }
// META: !"linx.tile.carrier:v1;layout=3;dtype=26;rows=32;cols=128;vrow=32;vcol=128"
