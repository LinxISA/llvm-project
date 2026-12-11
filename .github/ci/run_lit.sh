#!/usr/bin/env bash
# llvm-lit：使用本轮工具链实际选中的构建仓 SHA，独立重建 LLVM 测试树。
# 运行 LinxV5 回归测试，完整记录失败，不阻塞主门禁。
set -euo pipefail

fail() { printf '::error::%s\n' "$*"; exit 1; }
log()  { printf '\033[36m[lit-gate]\033[0m %s\n' "$*"; }

: "${TRACK:?need TRACK}"
: "${TCB_BRANCH:?need TCB_BRANCH}"
if [ "${GITHUB_EVENT_NAME:-}" = pull_request ]; then
  : "${TCB_SHA:?missing build repository SHA}"
fi
CLANG_TRIPLE="${CLANG_TRIPLE:-linx64v5-unknown-linux-musl}"
TCB_URL="https://github.com/LinxISA/linx-toolchain-build.git"

PR_SRC="${GITHUB_WORKSPACE:-$(pwd)}"
# 门禁传入 pre-check 校验过的固定 SHA；未传 PR_SHA 时使用当前检出树的 HEAD。
PR_SHA="${PR_SHA:-$(git -C "$PR_SRC" rev-parse HEAD 2>/dev/null || true)}"
[ -n "$PR_SHA" ] || fail "无法确定被测 commit（工作树 HEAD 解析失败）"
WORK_ROOT="${CI_WORK_ROOT:-$PR_SRC/../ci-work}"
mkdir -p "$WORK_ROOT"
WORK_ROOT="$(cd "$WORK_ROOT" && pwd)"
export GIT_LFS_SKIP_SMUDGE=1

# ── ccache 环境（与 build_toolchain.sh 严格一致）──
export CCACHE_DIR="${CCACHE_DIR:-$WORK_ROOT/ccache}"
export CCACHE_COMPRESS=true
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-4G}"
export CCACHE_BASEDIR="$WORK_ROOT"
mkdir -p "$CCACHE_DIR"
if [ -d /usr/lib/ccache ]; then export PATH="/usr/lib/ccache:$PATH"; fi

JOBS="${CI_MAX_JOBS:-$(nproc)}"
MEM_GB="$(free -g | awk '/^Mem:/{print $2}')"
MEM_GB="${MEM_GB:-8}"
LINK_JOBS="${CI_LINK_JOBS:-$(( MEM_GB / 7 > 0 ? MEM_GB / 7 : 1 ))}"
log "track=$TRACK  linx-toolchain-build=$TCB_BRANCH  jobs=$JOBS  link_jobs=$LINK_JOBS  PR=$PR_SHA"

# ── 证据收集（失败也由 workflow if:always() 上传）──
GATE_DIR="$PR_SRC/lit-artifacts"
LIT_SUMMARY="$WORK_ROOT/lit-summary.txt"
TCB=""
collect_evidence() {
  mkdir -p "$GATE_DIR"
  for report in lit-summary.txt lit-build.log ccache-before.txt ccache-after.txt; do
    if [ -f "$WORK_ROOT/$report" ]; then cp -f "$WORK_ROOT/$report" "$GATE_DIR/"; fi
  done
  return 0
}
trap collect_evidence EXIT

# ── ① 按本轮实际 SHA 检出构建仓；未提供 SHA 时使用配置分支 ──
TCB_CLONE_REF="$TCB_BRANCH"
TCB="$WORK_ROOT/toolchain-build"
rm -rf "$TCB"
if [ -n "${TCB_SHA:-}" ]; then
  git init -q "$TCB"
  git -C "$TCB" fetch --depth 1 "$TCB_URL" "$TCB_SHA"
  git -C "$TCB" checkout --detach FETCH_HEAD
  [ "$(git -C "$TCB" rev-parse HEAD)" = "$TCB_SHA" ] || fail "构建仓 SHA 不一致"
else
  git clone --depth 1 -b "$TCB_CLONE_REF" "$TCB_URL" "$TCB"
fi
cd "$TCB"

# ── ② 注入并核对被测 LLVM 源码；本任务不运行 init-src ──
rm -rf "$TCB/src/llvm-project"
mkdir -p "$TCB/src"
if ! cp -al "$PR_SRC" "$TCB/src/llvm-project" 2>/dev/null; then
  log "硬链拷贝不可用（跨文件系统），回退全量拷贝"
  rm -rf "$TCB/src/llvm-project"
  cp -a "$PR_SRC" "$TCB/src/llvm-project"
fi
injected="$(git -C "$TCB/src/llvm-project" rev-parse HEAD 2>/dev/null || true)"
[ "$injected" = "$PR_SHA" ] || fail "PR 注入校验失败：src/llvm-project=$injected，期望=$PR_SHA"
log "PR 注入校验通过：src/llvm-project @ $injected"

# ── ③ 重建 LLVM 测试所需的构建树，记录本任务的 ccache 统计 ──
LINK_PROTECT="-DLLVM_USE_LINKER=lld -DLLVM_PARALLEL_LINK_JOBS=${LINK_JOBS}"
export LLVM_CMAKE_FLAGS="$LINK_PROTECT"
ccache -s > "$WORK_ROOT/ccache-before.txt" 2>/dev/null || true
log "重建 LLVM 构建树（make build-llvm，链接保护：$LINK_PROTECT）"
make build-llvm WITH_TARGET="${WITH_TARGET:-linx64v5-linux-musl}" ENABLE_CCACHE=on THREADS="$JOBS" \
     LLVM_CMAKE_FLAGS="$LINK_PROTECT" 2>&1 | tee "$WORK_ROOT/lit-build.log"
ccache -s > "$WORK_ROOT/ccache-after.txt" 2>/dev/null || true
if grep -qE 'Cache hit\s+[1-9]' "$WORK_ROOT/ccache-after.txt" 2>/dev/null; then
  :  # 命中统计仅供排障，不做硬断言（首次/缓存淘汰后允许 miss，只是慢）
fi
log "ccache 命中情况（before/after 差值见 ccache-*.txt，随 Artifact 归档）"

# ── ④ llvm-lit 四套件：不按历史失败筛选，也不因测试失败提前停止 ──
LIT_BUILD="$TCB/build/build-llvm-musl"
LIT="$LIT_BUILD/bin/llvm-lit"
SRC="$TCB/src/llvm-project"
[ -x "$LIT" ] || fail "未找到 llvm-lit：$LIT_BUILD/bin/llvm-lit（make build-llvm 是否成功？）"
mkdir -p "$GATE_DIR"
printf 'llvm-project %s\nlinx-toolchain-build %s\n' "$injected" "$(git rev-parse HEAD)" > "$GATE_DIR/source-versions.txt"
TESTS=()
# lit 的环境选项优先于命令行；避免 Runner 环境过滤、分片或改写结果。
unset LIT_OPTS LIT_FILTER LIT_FILTER_OUT LIT_XFAIL LIT_XFAIL_NOT LIT_NUM_SHARDS LIT_RUN_SHARD
: > "$GATE_DIR/lit-discovered.txt"
for t in llvm/test/CodeGen/LinxV5 llvm/test/MC/LinxV5 lld/test/LinxV5 clang/test/LinxV5; do
  [ -d "$SRC/$t" ] || fail "缺少必跑目录：$t"
  TESTS+=("$SRC/$t")
  discovery_log="$GATE_DIR/discovery-${t%%/test/*}-$(basename "$(dirname "$t")").log"
  ( cd "$LIT_BUILD" && "$LIT" --show-tests "$SRC/$t" ) > "$discovery_log" 2>&1 \
    || fail "无法发现测试：$t"
  sed -n '/^-- Available Tests --$/,$s/^  \(.* :: .*\)$/\1/p' "$discovery_log" > "$GATE_DIR/discovery-tests.txt"
  [ -s "$GATE_DIR/discovery-tests.txt" ] || fail "未发现测试：$t"
  cat "$GATE_DIR/discovery-tests.txt" >> "$GATE_DIR/lit-discovered.txt"
done
LIT_JSON="$GATE_DIR/lit-results.json"
rm -f "$LIT_JSON"
lit_status=0
( cd "$LIT_BUILD" && "$LIT" --verbose --show-xfail --threads "$JOBS" --output "$LIT_JSON" "${TESTS[@]}" ) \
  2>&1 | tee "$LIT_SUMMARY" || lit_status=$?

# 核对结果完整性并列出所有失败，保留原始诊断以便定位。
python3 "$PR_SRC/.github/ci/check_lit_failures.py" \
  --report "$LIT_JSON" --discovered "$GATE_DIR/lit-discovered.txt" --lit-status "$lit_status" \
  2>&1 | tee "$GATE_DIR/lit-gate-report.txt"
