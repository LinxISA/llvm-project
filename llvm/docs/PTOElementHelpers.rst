Explicit Tile helpers and migration
===================================

Helpers must pass explicit Tile values, masks and dependencies using supported
instruction interfaces. Inlining can simplify ordinary carrier transport, but
does not establish an element region or recover a typed element view. LLVM no
longer specializes helper calls to prove element-region ownership or aliasing.

Ordinary Tile carrier transport, private-object promotion, inline-assembly
lifetime protection, physical descriptor checks, clockhands allocation and
relative offset generation remain. The explicit ``linx-local-tile-abi`` contract
is retained with its signature/descriptor validation and live-carrier rejection.
The removed LocalTileABIPromotion implementation depended exclusively on
``pto.element.view:v2`` and has no independent caller; it is not retained.
Shared handles still require their supported Shared-aware lifetime interfaces.

Workspace caller inventory
--------------------------

The adjacent 0.59 TileOP library retires TPARTELEMENT and view-only capability
macros and both experimental predicate::atomic_add adapters. Independent
storage, partition, assembly and mask APIs remain. The entry inventory and
release order are in ``PTOElementRetiredEntries.rst``. Hierarchical
loads and participant-mask examples use explicit Tile instructions. Its old
pragma assembly fixture is covered by the existing explicit hierarchy fixture.

In the adjacent 0.59 SuperNPUBench tree, the hashtable element and SoA-wide
reference kernels and the SIMT-style transpose reference used the retired
framework. This repository is outside the current change scope and remains
unmodified. Its maintainers must migrate those callers before building with
the updated compiler and TileOP library. The hashtable directory provides
independent TileOP masked/adaptive implementations; the transpose directory
provides ``transpose_nd_v3_2_1.hpp``. Their layout, guard and tail contracts
require separate review before migration. Archived evaluation sources under
``eval/`` remain historical records; the updated compiler rejects their old
pragma syntax when they are recompiled.
