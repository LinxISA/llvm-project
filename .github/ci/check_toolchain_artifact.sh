#!/usr/bin/env bash
set -euo pipefail

: "${PR_SHA:?need PR_SHA}" "${TCB_SHA:?need TCB_SHA}" "${PACKAGE_SHA:?need PACKAGE_SHA}"
cd "${1:?need artifact directory}"
[[ "$PACKAGE_SHA" =~ ^[0-9a-f]{64}$ ]]
printf '%s  linx_blockisa_llvm_musl.tar.gz\n' "$PACKAGE_SHA" | sha256sum --check
grep -Fx "llvm-project $PR_SHA" source-versions.txt
grep -Fx "linx-toolchain-build $TCB_SHA" source-versions.txt
