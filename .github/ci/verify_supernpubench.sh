#!/usr/bin/env bash
set -euo pipefail

mode=${1:-full}
case "$mode" in
  full|tadd-only|micro-only|one-level-only) ;;
  *) echo "Usage: $0 [full|tadd-only|micro-only|one-level-only]" >&2; exit 2 ;;
esac

: "${TRACK:?}" "${BENCH_REF:?}" "${ARTIFACT_DIR:?}" "${PR_SHA:?}" "${PACKAGE_SHA:?}"
expected_bench_sha=${EXPECTED_BENCH_SHA:-}
[[ "$TRACK" == main ]]
if [[ -n "$expected_bench_sha" && ! "$expected_bench_sha" =~ ^[0-9a-f]{40}$ ]]; then
  echo '::warning::Expected a full SuperNPUBench commit SHA'
  exit 1
fi
actual_bench_sha=''
bench_repo=https://github.com/PTO-ISA/SuperNPUBench.git
ROOT="${GITHUB_WORKSPACE:-$(pwd)}"
CI_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
GATE="${BENCH_EVIDENCE_DIR:-$ROOT/bench-artifacts}"
mkdir -p "$GATE"
GATE=$(cd -- "$GATE" && pwd)
WORK=$(mktemp -d "${RUNNER_TEMP:-/tmp}/bench-gate.XXXXXX")
stage=artifact
case_id=setup
# Record the last stage and exit status before removing the temporary checkout.
finish() {
  local status=$?
  python3 - "$GATE" "$TRACK" "$BENCH_REF" "$actual_bench_sha" "$PR_SHA" "$PACKAGE_SHA" "$case_id" "$stage" "$status" <<'PY'
import hashlib
import json
from pathlib import Path
import sys

gate = Path(sys.argv[1])
keys = ('track', 'bench_ref', 'bench_sha', 'llvm_sha', 'package_sha256', 'case', 'stage')
manifest = dict(zip(keys, sys.argv[2:-1]))
manifest['exit_status'] = int(sys.argv[-1])
manifest['files'] = {p.relative_to(gate).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                     for p in sorted(gate.glob('*/*')) if p.is_file()}
(gate / 'case-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
PY
  rm -rf "$WORK"
}
trap finish EXIT

# Verify the toolchain bundle and unpack the compiler used by this check.
bash "$CI_DIR/check_toolchain_artifact.sh" "$ARTIFACT_DIR"
cp "$ARTIFACT_DIR/source-versions.txt" "$GATE/"
tar -xzf "$ARTIFACT_DIR/linx_blockisa_llvm_musl.tar.gz" -C "$WORK"
COMPILER_DIR="$WORK/linx_blockisa_llvm_musl/bin"
# Check out the configured Bench source and record the revision actually used.
stage=checkout
checkout_bench() {
  if [[ -n "$expected_bench_sha" ]]; then
    # A historical commit is not necessarily the tip of a branch or tag.
    # Only these source directories are used by the gate; skip historical eval data.
    git init -q "$WORK/bench" &&
      git -C "$WORK/bench" remote add origin "$bench_repo" &&
      git -C "$WORK/bench" config remote.origin.promisor true &&
      git -C "$WORK/bench" config remote.origin.partialclonefilter blob:none &&
      git -C "$WORK/bench" sparse-checkout set benchmark microbenchmark &&
      timeout --kill-after=5s 150s git -C "$WORK/bench" fetch --no-tags --depth 1 --filter=blob:none origin "$expected_bench_sha" &&
      timeout --kill-after=5s 150s git -C "$WORK/bench" checkout -q --detach FETCH_HEAD
  else
    timeout --kill-after=5s 150s git clone --depth 1 --branch "$BENCH_REF" "$bench_repo" "$WORK/bench"
  fi
}
for attempt in {1..10}; do
  echo "Checking out SuperNPUBench (${expected_bench_sha:-$BENCH_REF}), attempt $attempt/10"
  if GIT_TERMINAL_PROMPT=0 GIT_LFS_SKIP_SMUDGE=1 checkout_bench; then
    break
  else
    checkout_status=$?
  fi
  if (( attempt == 10 )); then
    echo "::warning::Failed to check out SuperNPUBench after 10 attempts (exit $checkout_status)"
    exit "$checkout_status"
  fi
  rm -rf -- "$WORK/bench"
  sleep 10
done
cd "$WORK/bench"
if [[ -z "$expected_bench_sha" ]] && [[ $(git symbolic-ref -q HEAD) != "refs/heads/$BENCH_REF" ]]; then
  echo "::warning::Expected SuperNPUBench branch $BENCH_REF, not a tag"
  exit 1
fi
actual_bench_sha=$(git rev-parse HEAD)
if [[ -n "$expected_bench_sha" && "$actual_bench_sha" != "$expected_bench_sha" ]]; then
  echo "::warning::SuperNPUBench SHA mismatch: expected $expected_bench_sha, got $actual_bench_sha"
  exit 1
fi
printf 'SuperNPUBench %s @ %s\n' "$BENCH_REF" "$actual_bench_sha"
if [[ -n "${GITHUB_OUTPUT:-}" ]]; then
  printf 'bench-sha=%s\n' "$actual_bench_sha" >> "$GITHUB_OUTPUT"
fi

if [[ "$mode" == one-level-only ]]; then
  case_id=one-level
  stage=one-level
  # QLI embeds generated data at link time. Prepare its Python dependencies
  # without modifying the runner's system Python.
  if ! python3 -c 'import numpy; from ml_dtypes import float8_e4m3fn'; then
    python3 -m venv "$WORK/one-level-venv"
    export PATH="$WORK/one-level-venv/bin:$PATH"
    python3 -m pip install numpy ml_dtypes 2>&1 | tee "$GATE/python-deps.log"
  fi
  # Build each upstream default suite and collect its ELF and disassembly results.
  COMPILER_DIR="$COMPILER_DIR" PLAT=linx baremetal=off QSMLA_DATA_ROOT="$WORK/qsmla-data" \
    python3 "$CI_DIR/check_one_level_compile.py" benchmark/one-level-arch "$GATE"
  stage=complete
  exit 0
fi

if [[ "$mode" == micro-only ]]; then
  case_id=microbenchmark
  # Build and disassemble all active cases with self-check code linked in; skip execution.
  stage=micro-runner
  mkdir -p "$GATE/report"
  runner_status=0
  PLAT=linx python3 microbenchmark/run_all.py \
    --compiler-dir "$COMPILER_DIR" --category all --res-check --skip-run \
    --out "$GATE/report" 2>&1 | tee "$GATE/report/runner.log" || runner_status=$?
  # Inspect every result even if the runner failed, and report the phase of each failure.
  stage=micro-report
  report_status=0
  python3 - microbenchmark/coverage.json "$GATE/report/result.json" <<'PY' || report_status=$?
import json
from collections import Counter
from pathlib import Path
import sys

try:
    coverage = json.loads(Path(sys.argv[1]).read_text())
    report = json.loads(Path(sys.argv[2]).read_text())
except (OSError, ValueError) as error:
    sys.exit(f'FAIL [report] Cannot read microbenchmark results: {error}; see report/runner.log')
expected = Counter((case['family'], case['name']) for case in coverage['active'])
reported = Counter()
failed = False


def fail(stage, subject, reason):
    global failed
    failed = True
    print(f'FAIL [{stage}] {subject}: {reason}')


for case in report['results']:
    key = (case['family'], case['name'])
    reported[key] += 1
    name = '/'.join(key)
    state = case['state']
    if state == 'COMPILE_FAIL':
        fail('compile/link', name, 'no ELF produced (COMPILE_FAIL)')
        continue
    if state not in ('NOT_RUN', 'DISS_MISSING_OPCODE'):
        fail('report', name, f'unexpected state in compile-only mode: {state}')
        continue
    for field, phase in (('elf', 'compile/link'), ('diss', 'disassembly')):
        value = case.get(field)
        path = Path(value) if value else None
        if path is None or not path.is_file() or path.stat().st_size == 0:
            fail(phase, name, f'missing or empty {field}: {value}')
        elif field == 'diss' and state == 'DISS_MISSING_OPCODE':
            fail('opcode check', name, f'expected {case.get("expected_opcode")} in {path}')

for key in sorted(expected - reported):
    fail('report', '/'.join(key), 'missing active case result')
for key in sorted(reported - expected):
    fail('report', '/'.join(key), 'duplicate or unexpected case result')
if not expected or report['res_check'] is not True:
    fail('report', 'microbenchmark', 'expected a nonempty active suite with res_check enabled')
if report['build_returncode'] != 0:
    fail('batch build', 'microbenchmark', f'exit {report["build_returncode"]}; see report/compile.log')
if failed:
    sys.exit(1)
print(f'Compiled and disassembled {sum(expected.values())} active microbenchmarks')
PY
  if (( runner_status != 0 )); then
    echo "FAIL [runner] microbenchmark: exit $runner_status; see report/runner.log and report/compile.log"
    exit "$runner_status"
  fi
  (( report_status == 0 )) || exit "$report_status"
  stage=complete
  exit 0
fi

verify_case() {
  case_id=$1
  local directory=$2 elf=$3 instructions=$4
  shift 4
  local evidence="$GATE/$case_id" status=0 instruction
  mkdir -p "$evidence"
  # Compile and link one smoke case; keep its build log and any generated ELF.
  stage=build
  make -C "$directory" COMPILER_DIR="$COMPILER_DIR" PLAT=linx "$@" all 2>&1 | tee "$evidence/build.log" || status=$?
  if [[ -f "$elf" ]]; then cp "$elf" "$evidence/"; fi
  (( status == 0 )) || return "$status"
  # The model smoke checks the ELF itself and does not require disassembly checks.
  if [[ "$mode" == tadd-only ]]; then return 0; fi
  # Check that the output is a nonempty LinxV5 ELF with the expected header.
  stage=elf
  [[ -s "$elf" ]] || { echo "::warning::Missing expected ELF: $elf"; return 1; }
  python3 - "$elf" <<'PY'
import sys
with open(sys.argv[1], 'rb') as elf:
    header = elf.read(64)
if (len(header) != 64 or header[:7] != b'\x7fELF\x02\x01\x01'
        or int.from_bytes(header[16:18], 'little') not in (2, 3)
        or int.from_bytes(header[18:20], 'little') != 0xe9):
    sys.exit('Expected an ELF64 little-endian LinxV5 executable')
PY
  # Disassemble with the same toolchain and capture objdump diagnostics separately.
  stage=disassemble
  local diss="$evidence/$(basename "$elf").diss" diagnostics="$evidence/objdump.log"
  "$COMPILER_DIR/llvm-objdump" -d "$elf" > "$diss" 2> "$diagnostics" || status=$?
  if (( status != 0 )); then
    cat "$diagnostics" >&2
    return "$status"
  fi
  # Match expected mnemonics on instruction lines in the disassembly.
  stage=instructions
  for instruction in $instructions; do
    local mnemonic=$instruction
    if [[ "$instruction" == TMATMUL ]]; then mnemonic='TMATMUL(\.(ACC|BIAS))?'; fi
    if ! grep -Eiq "^[[:space:]]*[[:xdigit:]]+:[[:space:]]+([[:xdigit:]]{2,16}[[:space:]]+)*(BSTART\.[[:alnum:]_.]+[[:space:]]+)?${mnemonic}([[:space:],]|$)" "$diss"; then
      echo "::warning::$case_id: missing $instruction in instruction lines"
      return 1
    fi
  done
}

# The same TADD source serves the compile smoke and the standalone gfrun build.
verify_case tadd microbenchmark/vector \
  output/res_check/microbenchmark/vector/elf/vector/tadd_fp32_16x16.elf \
  'TLOAD TADD TSTORE' TESTCASE=tadd_fp32_16x16 res_check=on

if [[ "$mode" == tadd-only ]]; then
  stage=complete
  exit 0
fi

# The full smoke check adds four representative one-level configurations.
test_root=benchmark/one-level-arch/test
output=benchmark/one-level-arch/output
verify_case matmul "$test_root/kernel/matmul" \
  "$output/kernel/matmul/elf/kernel_matmul_matmul_shared_B1_M256_N256_K256_tM32_tN32_tK32.elf" \
  TMATMUL TESTCASE=matmul_shared DTYPE=float B=1 M=256 N=256 K=256 tM=32 tN=32 tK=32
verify_case fa "$test_root/kernel/fa" \
  "$output/kernel/fa/elf/kernel_fa_fa_2d_unroll_gmma_Sq512_Skv512_Tm16_Tk16_X1_Y1_CubeFP32_VectorFP32.elf" \
  TMATMUL TESTCASE=fa_2d_unroll_gmma Sq=512 Skv=512 Tm=16 Tk=16 X_dim=1 Y_dim=1 FA_MODE=FP32_VECFP32
verify_case reducemax_row "$test_root/kernel/reduction/reducemax_row" \
  "$output/kernel/reduction/reducemax_row/elf/kernel_reduction_reducemax_row_reducemax_row_PE4.elf" \
  TROWMAX TESTCASE=reducemax_row PE_NUM=4
verify_case topk_tiled "$test_root/kernel/multi_thread/topk_tiled" \
  "$output/kernel/multi_thread/topk_tiled/elf/kernel_multi_thread_topk_tiled_topk_tiled_PE4.elf" \
  TCMPS TESTCASE=topk_tiled PE_NUM=4
stage=complete
