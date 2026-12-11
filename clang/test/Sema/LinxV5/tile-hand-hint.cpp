// RUN: %clang_cc1 -triple linx64v5-unknown-linux-musl -fsyntax-only -verify %s

typedef unsigned int tile_vec __attribute__((ext_vector_type(32)));
typedef float small_vec __attribute__((ext_vector_type(4)));

void test_valid(tile_vec v) {
  tile_vec a = __builtin_linxv5_tile_hand_hint(v, 0, 0);
  tile_vec t = __builtin_linxv5_tile_hand_hint(v, 1, 0);
  tile_vec u = __builtin_linxv5_tile_hand_hint(v, 2, 0);
  tile_vec m = __builtin_linxv5_tile_hand_hint(v, 3, 1);
  tile_vec n = __builtin_linxv5_tile_hand_hint(v, 4, 1);
  (void)a; (void)t; (void)u; (void)m; (void)n;
}

void test_invalid(tile_vec v, small_vec sv, int x) {
  (void)__builtin_linxv5_tile_hand_hint(x, 1, 0); // expected-error {{first argument to __builtin_linxv5_tile_hand_hint must be a Local Tile vector type (>= 128 bytes), but got 'int'}}
  (void)__builtin_linxv5_tile_hand_hint(sv, 2, 0); // expected-error {{first argument to __builtin_linxv5_tile_hand_hint must be a Local Tile vector type (>= 128 bytes), but got 'small_vec'}}
  (void)__builtin_linxv5_tile_hand_hint(v, 5, 0); // expected-error {{argument value 5 is outside the valid range [0, 4]}}
  (void)__builtin_linxv5_tile_hand_hint(v, -1, 0); // expected-error {{argument value -1 is outside the valid range [0, 4]}}
  (void)__builtin_linxv5_tile_hand_hint(v, 2, 2); // expected-error {{argument value 2 is outside the valid range [0, 1]}}
  (void)__builtin_linxv5_tile_hand_hint(v, 2, -1); // expected-error {{argument value -1 is outside the valid range [0, 1]}}
  (void)__builtin_linxv5_tile_hand_hint(v, x, 0); // expected-error {{argument to '__builtin_linxv5_tile_hand_hint' must be a constant integer}}
  (void)__builtin_linxv5_tile_hand_hint(v, 2, x); // expected-error {{argument to '__builtin_linxv5_tile_hand_hint' must be a constant integer}}
  (void)__builtin_linxv5_tile_hand_hint(v, 2); // expected-error {{too few arguments to function call, expected 3, have 2}}
  (void)__builtin_linxv5_tile_hand_hint(v, 2, 0, 1); // expected-error {{too many arguments to function call, expected 3, have 4}}
}
