PTO structured-language boundary (0.59)
======================================

Linx-specific element-for and element-if region compilation has been removed.
``#pragma pto element for`` and the legacy ``#pragma linx elementwise`` spelling
produce an error, including when unknown pragma warnings are disabled. Typed
``pto.element.view:`` annotations also produce an error at their declaration. Ordinary
C/C++ ``for`` and ``if`` retain their ordinary language semantics.

Upper-level lowering
--------------------

A structured language and its compiler own iteration domains, nested loops,
dynamic exits, loop-carried values, short circuit evaluation, active sets,
reconvergence and result merging. They also own Tile shapes/layouts, partitioning,
temporary results, predicate representation and conversions. Memory conflicts,
atomic event counts, inactive access/fault suppression and explicit ordering
must be resolved before entering LLVM.

LLVM receives operations with explicit operands and results, explicit PE_MASK
and supported GPR/PredicateCell ExecutionMask operands, ordinary control flow,
and data and effect dependencies. It optimizes these contracts, selects
instructions, allocates registers, preserves publication/lifetime effects and
computes relative register indices. It never recovers structured element regions
from CFG/SSA, helper context or loop metadata. Generic LLVM vector/VP support
is independent of the removed Linx region framework.

Retired interfaces
------------------

All ``linx-v5-element-*`` pipelines and their legacy wrappers are removed,
including region preparation/promotion, predication, Tile legalization, call
context analysis and generic element preparation. The
``-linxv5-enable-generic-element`` and ``-linxv5-force-element-tile-mask`` options
are removed. The diagnostic-only Tile contract verifier rejects old
``llvm.loop.linx.pto.element.*``, ``linx.pto.element.*``, ``linx.elementwise*``
and ``pto.element.view:`` contracts on O0/O2 and direct IR codegen paths.

The four ``llvm.linx.experimental.element.{region,view,atomic.add,scatter}``
intermediates and ``llvm.linx.experimental.ew.mask.*`` logical-mask intrinsics
are removed. Use ordinary LLVM scalar/vector logic to build explicit masks in
the upper layer; there is no region sentinel, implicit owner or mask SSA pass.

Independent instruction interfaces
----------------------------------

The existing ``llvm.linx.experimental.ew.*`` Tile instruction interfaces
(other than ``ew.mask.*``) remain available directly. Their historical ``ew``
name does not enable a language mode. They carry explicit shape, dtype, layout,
operation and predicate operands and are validated during instruction lowering.
Examples include masked TADD/TSUB, binary Tile arithmetic, TLEA, comparisons,
TSEL and indexed gather/scatter/atomic update. Clang's corresponding
``ew_*`` builtins and inline assembly remain independent entry points.

Indexed LLVM intrinsics consume byte displacements; C-facing indexed builtins
insert explicit TLEA scaling from logical indices. GPR low/high execution-mask
words and PredicateCell carriers obey each instruction's supported geometry,
inversion and inactive-result controls. PE_MASK is a separate participant mask.
An explicit mask must suppress inactive reads, faults and numerical status
where that operation specifies suppression; masking a result after an
unconditional access is not an equivalent lowering. Memory/atomic operations
retain conservative effects and request scope. Atomic event counts, conflicting
scatter order, and dependencies must be expressed by the producer, not inferred
from a retired source loop. No numerical-status, publication or lifecycle
contract is relaxed by this removal.

Migration
---------

Replace typed element views and annotated scalar loops with explicit Tile
operations (including comparisons, TSEL, execution masks and indexed TLSU), or
lower them in a structured language compiler. TileOP ``ElementTile`` storage,
TPARTVIEW/TASSEMBLY, explicit predicated instructions, ordinary Tile carrier
transport and lifecycle handling remain useful independently. The former
TPARTELEMENT API and its view capability macros are retired. See
``PTOElementHelpers.rst`` for call boundaries and caller inventory.
