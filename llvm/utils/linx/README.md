# Scoped Scalar GM instructions (PTO #416)

The covered normative forms are pinned to the pto-spec commit recorded in
`scoped-scalar-forms.json`. No network or adjacent repository is required when
building LLVM. Update the pin deliberately when the owner changes.

Generate LLVM TableGen records, then check or regenerate the derived files:

```sh
llvm-tblgen -I llvm/include -I llvm/lib/Target/LinxV5 -dump-json \
  llvm/lib/Target/LinxV5/LinxV5.td -o /tmp/linx-records.json
python3 llvm/utils/linx/generate-scoped-scalar.py --records /tmp/linx-records.json --check
python3 llvm/utils/linx/verify-scoped-scalar.py --bin-dir /path/to/build/bin
```

The generated variants reuse the existing instruction's operand definitions,
implicit register uses/defs, constraints, scheduling and request flags. Code
generation variants constrain the first allocation stage to global registers;
the second allocation stage restores the full architectural operand classes. The
manifest enumerates 235 accepted mnemonic families; LLVM has multiple records
for some operand-modifier alternatives. Only covered records receive scoped
forms, including their permitted aq/rl/far modifiers. DMA/Prefetch and SIMT `.brg` are excluded.

Explicit `.private/.intra/.inter` forms are always eight bytes, with a single
retirement boundary. Scope is per request, not a prefix or persistent register.
The MC emitter encodes original operands using their original encoder and moves
fixups into the payload. Direct PC-relative fixups compensate the moved place
by +2, preserving the outer TPC base. Paired low relocations keep their HI
anchor. No RELAX marker is emitted for the carrier.

Clang exposes `__builtin_linx_scalar_load/store/atomic`. See IntrinsicsLinx.td
for selector values. These conservative intrinsics cannot be speculated or
replaced with unscoped memory accesses. Their effects include normal GM
aliasing; scopes are not separate address spaces. Raw builtin access widths
must be naturally aligned; TileOp byte helpers cover arbitrary alignment.

Ordinary Scalar loads, stores and memory copies use Private scope and retain
normal LLVM memory semantics and optimization. Parameters, globals, pointer
escape and calls do not infer sharing. Shared accesses select IntraCore or
InterCore on each load/store/atomic builtin or library view operation. There
is no function-level scope attribute or scope propagation across calls.
Shared copies and initialization must use explicit scoped operations throughout
the implementation, including runtime library boundaries. The legacy
`-mlinx-runtime-intra-abi` flag is accepted as a compatibility no-op.

Native Tile carriers retain their fixed IntraCore lowering, including Tile
transport and spills; ordinary Scalar spills remain Private. SIMT bodies and
DMA/bridge requests keep their own semantics. Inline assembly owns its encoded
requests and must describe memory effects accurately.

Shareability does not imply memory order or a cache policy. Scalar/Tile data
exchange must follow ISA scope and domain identity rules; if Scalar IntraCore is
required, select it explicitly on every participating Scalar access.
The target model must implement scoped decoding, request provenance and
reservation rules before these binaries can be executed there.

Validation includes 2,958 normative encoding witnesses (zero/nonzero operands,
all permitted ordering/far modifiers and three scopes), reserved carriers,
relax/no-relax links and paired PC-relative lows, Clang diagnostics, native
atomic/load/store codegen, stack addresses and TileOp mixed TLOAD/TSTORE objects.
The generated witness manifest includes the spec's ordering-field positions.

Loop tests verify machine instructions before the final Local-register rewrite,
then check final assembly separately: the existing block-header representation
places control-flow headers before their bodies and fails the generic final
successor verifier. Straight-line scoped code has full machine verification.

The broader MC/LinxV5 run currently has eight failures in Tile
macro fixtures (TCMP/TSEL form ambiguity, matrix macro folding and legacy
TLOAD/TSTORE syntax). These are outside the scoped Scalar regression set;
the run reports 110 passed and one expected failure. See the workspace log
`build/issue416-mc-regression.log` for the exact diagnostics.

Private-default validation covers unannotated O0/O2/O3 C code, escaping and
merged stack objects, integer addresses, globals, ordinary memory copies,
small vectors, native Tile carriers and external/indirect calls. Explicit
scoped tests cover IntraCore/InterCore loads, stores, copies and atomics.
The element-region fixtures were retired by issue #195; current language and
instruction boundaries are documented in `llvm/docs/PTOElementFor.rst`.
