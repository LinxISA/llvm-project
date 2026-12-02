Retired element instruction entries
===================================

This inventory covers the checked-in LLVM and TileOP sources after element
region removal and before the review follow-up (LLVM 34372be275 and TileOP
9f0c4b0684). The adjacent SuperNPUBench tree had no direct calls to these
builtin or intrinsic names. Its separate source region callers are documented
in ``PTOElementHelpers.rst``.

Clang builtins
--------------

.. list-table::
   :header-rows: 1

   * - Builtin
     - Callers after region removal
   * - ``ew_tadd_masked``
     - Regression tests and the retired element-if-demo.
   * - ``ew_tsub_masked``
     - Regression tests only.
   * - ``ew_tlea``
     - Regression tests only.
   * - ``ew_mgather_masked``
     - Regression tests only.
   * - ``ew_mscatter_masked``
     - Regression tests only.
   * - ``ew_mgather_add``
     - Regression tests only.
   * - ``ew_mscatter_add``
     - Regression tests only.
   * - ``ew_mscatter_add_predicate``
     - TileOP predicate::atomic_add without range.
   * - ``ew_mgather_masked_range``
     - Regression tests only.
   * - ``ew_mscatter_masked_range``
     - Regression tests only.
   * - ``ew_mgather_add_range``
     - Regression tests only.
   * - ``ew_mscatter_add_range``
     - Regression tests only.
   * - ``ew_mscatter_add_predicate_range``
     - TileOP predicate::atomic_add with IndexedByteRange.

LLVM intrinsics
---------------

The names below have the prefix ``llvm.linx.experimental.ew.``.

.. list-table::
   :header-rows: 1

   * - Intrinsic suffix
     - Producer after region removal
   * - ``cube.matmul.masked``
     - Direct IR regression tests only.
   * - ``tadd.masked``
     - Clang ``ew_tadd_masked``. Its callers are listed above.
   * - ``tsub.masked``
     - Clang ``ew_tsub_masked``. Its callers are listed above.
   * - ``tbinary``
     - Direct IR regression tests only.
   * - ``tbinary.gpr.masked``
     - Direct IR regression tests only.
   * - ``tneg.gpr.masked``
     - Direct IR regression tests only.
   * - ``tcvt.gpr.masked``
     - Direct IR regression tests only.
   * - ``tlea``
     - Clang ``ew_tlea`` and the indexed ew builtin emitters.
   * - ``tci``
     - Direct IR regression tests only.
   * - ``tci.row``
     - Direct IR regression tests only.
   * - ``tcmps.gpr``
     - Direct IR regression tests only.
   * - ``tcmps.gpr.masked``
     - Direct IR regression tests only.
   * - ``tcmp.gpr.masked``
     - Direct IR regression tests only.
   * - ``tcmp``
     - Direct IR regression tests only.
   * - ``tcmp.row``
     - Direct IR regression tests only.
   * - ``tcmp.gpr``
     - Direct IR regression tests only.
   * - ``tsel``
     - Direct IR regression tests only.
   * - ``tsel.row``
     - Direct IR regression tests only.
   * - ``tsel.gpr``
     - Direct IR regression tests only.
   * - ``texpands``
     - Direct IR regression tests only.
   * - ``texpands.row``
     - Direct IR regression tests only.
   * - ``mgather.masked``
     - Clang ``ew_mgather_masked``. Its callers are listed above.
   * - ``mgather.tile.masked``
     - Direct IR regression tests only.
   * - ``mgather.gpr.masked``
     - Direct IR regression tests only.
   * - ``mscatter.masked``
     - Clang ``ew_mscatter_masked``. Its callers are listed above.
   * - ``mscatter.gpr.masked``
     - Direct IR regression tests only.
   * - ``mgather.add``
     - Clang ``ew_mgather_add``. Its callers are listed above.
   * - ``mgather.add.masked``
     - Direct IR regression tests only.
   * - ``mscatter.add``
     - Clang ``ew_mscatter_add``. Its callers are listed above.
   * - ``mscatter.add.predicate``
     - Clang ``ew_mscatter_add_predicate``. Its callers are listed above.
   * - ``mgather.masked.range``
     - Clang ``ew_mgather_masked_range``. Its callers are listed above.
   * - ``mgather.gpr.masked.range``
     - Direct IR regression tests only.
   * - ``mscatter.masked.range``
     - Clang ``ew_mscatter_masked_range``. Its callers are listed above.
   * - ``mscatter.gpr.masked.range``
     - Direct IR regression tests only.
   * - ``mgather.add.range``
     - Clang ``ew_mgather_add_range``. Its callers are listed above.
   * - ``mgather.add.masked.range``
     - Direct IR regression tests only.
   * - ``mscatter.add.range``
     - Clang ``ew_mscatter_add_range``. Its callers are listed above.
   * - ``mscatter.add.predicate.range``
     - Clang ``ew_mscatter_add_predicate_range``. Its callers are listed above.

TileOP and compiler release order
---------------------------------

Publish the TileOP headers from LinxISA/Linx-TileOP-API#349 first. The updated
headers have no dependency on the retired builtins and work with the previous
compiler. Then publish LLVM #196. Applications calling either experimental
``predicate::atomic_add`` overload need to remove the old call before upgrading.

Explicit comparisons, selection, predicate scatter, atomic TSTORE and unmasked
MSCATTER_ADD keep their existing interfaces. Ordinary TileOP assembly, encodings,
and independent descriptor and lifetime tests keep their existing coverage.
The unified public MSCATTER_ADD ExecutionMask API, including range forms, is
tracked separately in LinxISA/Linx-TileOP-API#353.


Target branch coordination
--------------------------

The latest 0.59 already removed function PE domains in LLVM #194 and moved
TileOP producers and consumers to explicit PE masks in #346. This PR preserves
those changes. It does not restore PE-domain annotations, specialization or
raw-IR pass registration. Participant masks are carried by each instruction;
TileArray writer masks do not rewrite adjacent producer/consumer operations.
