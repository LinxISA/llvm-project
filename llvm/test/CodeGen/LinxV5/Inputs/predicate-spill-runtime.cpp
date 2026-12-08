// Hosted execution driver for predicate-spill-ra.mir. Compile the MIR through
// greedy/virtregrewriter and then the normal TileFixup-to-object pipeline;
// link that object with this driver and the standard hosted runtime.
#include <stdint.h>

extern "C" void u16_m32(uint16_t *, uint16_t *);
extern "C" void s16_m16(int16_t *, int16_t *);
extern "C" void u32_m16(uint32_t *, uint32_t *);
extern "C" void s32_m32(int32_t *, int32_t *);

alignas(4096) uint16_t InU16[96], OutU16[96];
alignas(4096) int16_t InS16[55], OutS16[55];
alignas(4096) uint32_t InU32[48], OutU32[48];
alignas(4096) int32_t InS32[35], OutS32[35];

template <class T, unsigned N>
bool check(void (*RoundTrip)(T *, T *), T (&Input)[N], T (&Output)[N]) {
  for (unsigned I = 0; I != N; ++I)
    Input[I] = I % 3 ? 7 : 0;
  RoundTrip(Input, Output);
  for (unsigned I = 0; I != N; ++I)
    if (Output[I] != (I % 3 ? 19 : 73))
      return false;
  return true;
}

int main() {
  if (!check(u16_m32, InU16, OutU16))
    return 1;
  if (!check(s16_m16, InS16, OutS16))
    return 2;
  if (!check(u32_m16, InU32, OutU32))
    return 3;
  if (!check(s32_m32, InS32, OutS32))
    return 4;
  return 0;
}
