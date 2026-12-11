// RUN: %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -DTEST_VALID -S -emit-llvm %s -o - | FileCheck %s --check-prefix=IR
// RUN: %clang -target linx64v5 -mlxbc -O0 -mllvm -enable-all-vector-as-tilereg=true -DTEST_VALID -S -emit-llvm %s -o - | FileCheck %s --check-prefix=IR-O0
// RUN: not %clang -target linx64v5 -mlxbc -O2 -mllvm -enable-all-vector-as-tilereg=true -DTEST_BAD_LOAD -S -emit-llvm %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=REJECT-LOAD

typedef unsigned int tile_vec __attribute__((ext_vector_type(32)));

#if defined(TEST_VALID)
// Verify hand=0 (Auto) folds away completely in Clang CodeGen, while non-zero
// hand emits @llvm.linx.tile.hand.hint and passes LinxV5TileContractVerifier.
//
// IR-LABEL: define dso_local void @test_auto_folds
// IR-NOT: llvm.linx.tile.hand.hint
// IR: ret void
// IR-O0-LABEL: define dso_local void @test_auto_folds
// IR-O0-NOT: llvm.linx.tile.hand.hint
// IR-O0: ret void
extern "C" void test_auto_folds() {
  tile_vec v;
  asm volatile("" : "=Tr"(v));
  v = __builtin_linxv5_tile_hand_hint(v, 0, 0);
  asm volatile("" : : "Tr"(v));
}

// IR-LABEL: define dso_local void @test_emit_hint
// IR: call <32 x i32> @llvm.linx.tile.hand.hint.v32i32(<32 x i32> %{{.+}}, i32 2, i32 0)
// IR: ret void
// IR-O0-LABEL: define dso_local void @test_emit_hint
// IR-O0: call <32 x i32> @llvm.linx.tile.hand.hint.v32i32(<32 x i32> %{{.+}}, i32 2, i32 0)
// IR-O0: ret void
extern "C" void test_emit_hint() {
  tile_vec v;
  asm volatile("" : "=Tr"(v));
  v = __builtin_linxv5_tile_hand_hint(v, 2, 0);
  asm volatile("" : : "Tr"(v));
}
#elif defined(TEST_BAD_LOAD)
// PR #213 fail-closed contract: LinxV5TileContractVerifier must recognize
// Intrinsic::linx_tile_hand_hint as a Tile carrier and reject raw vector
// memory loads feeding it.
//
// REJECT-LOAD: error: {{.*}}non-inlined Tile carrier memory load is not supported
extern "C" __attribute__((noinline)) void bad_load_to_hint(const tile_vec *p) {
  tile_vec v = *p;
  v = __builtin_linxv5_tile_hand_hint(v, 2, 0);
  asm volatile("" : : "Tr"(v));
}
#endif
