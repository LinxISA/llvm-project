#!/usr/bin/env bash
set -euo pipefail

if [[ $(id -un) != llvm-ci ]]; then
  echo '::error::Expected the server runner to use llvm-ci' >&2
  exit 1
fi

# Use job-local build state. Dependency refs are resolved by the gate scripts
# from their original upstream URLs using the configured version pins.
work=$(mktemp -d "${RUNNER_TEMP:?}/llvm-pr.XXXXXX")
jobs=$(nproc)
if (( jobs > 12 )); then jobs=12; fi
printf 'CI_WORK_ROOT=%s\nCCACHE_DIR=%s/ccache\nCI_MAX_JOBS=%s\nCI_LINK_JOBS=2\nGIT_TERMINAL_PROMPT=0\n' \
  "$work" "$work" "$jobs" >> "${GITHUB_ENV:?}"
