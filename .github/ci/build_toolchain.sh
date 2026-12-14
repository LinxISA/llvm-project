#!/usr/bin/env bash
# 自有 Runner 上的 build-toolchain：构建并自检完整工具链，按本轮配置快照选择配套版本。
# 与 run_lit.sh 保持 LLVM 构建参数一致；两个 Job 各自使用独立的构建目录和 ccache。
set -euo pipefail

fail() { printf '::error::%s\n' "$*"; exit 1; }
log()  { printf '\033[36m[build-gate]\033[0m %s\n' "$*"; }

: "${TRACK:?need TRACK}"
: "${TCB_BRANCH:?need TCB_BRANCH}"
WITH_TARGET="${WITH_TARGET:-linx64v5-linux-musl}"
CLANG_TRIPLE="${CLANG_TRIPLE:-linx64v5-unknown-linux-musl}"
TCB_URL="https://github.com/LinxISA/linx-toolchain-build.git"

PR_SRC="${GITHUB_WORKSPACE:-$(pwd)}"
CI_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export CI_GIT_RETRY_SCRIPT="$CI_DIR/retry_git.sh"
# 门禁传入 pre-check 校验过的固定 SHA，后续用它核对注入的源码。
# 未传 PR_SHA 时（如本地执行），使用当前检出树的 HEAD。
PR_SHA="${PR_SHA:-$(git -C "$PR_SRC" rev-parse HEAD 2>/dev/null || true)}"
[ -n "$PR_SHA" ] || fail "无法确定被测 commit（工作树 HEAD 解析失败）"
WORK_ROOT="${CI_WORK_ROOT:-$PR_SRC/../ci-work}"
mkdir -p "$WORK_ROOT"
WORK_ROOT="$(cd "$WORK_ROOT" && pwd)"
export GIT_LFS_SKIP_SMUDGE=1

# ── ccache 环境 ──
export CCACHE_DIR="${CCACHE_DIR:-$WORK_ROOT/ccache}"
export CCACHE_COMPRESS=true
export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-4G}"
export CCACHE_BASEDIR="$WORK_ROOT"
mkdir -p "$CCACHE_DIR"
if [ -d /usr/lib/ccache ]; then export PATH="/usr/lib/ccache:$PATH"; fi

# ── 构建并发：优先使用 Runner 设置，未设置时按 CPU 和内存估算 ──
JOBS="${CI_MAX_JOBS:-$(nproc)}"
MEM_GB="$(free -g | awk '/^Mem:/{print $2}')"
MEM_GB="${MEM_GB:-8}"
LINK_JOBS="${CI_LINK_JOBS:-$(( MEM_GB / 7 > 0 ? MEM_GB / 7 : 1 ))}"
log "track=$TRACK  linx-toolchain-build=$TCB_BRANCH  jobs=$JOBS  link_jobs=$LINK_JOBS  PR=$PR_SHA"

# ── 证据收集（失败也由 workflow if:always() 上传）──
GATE_DIR="$PR_SRC/gate-artifacts"
TCB=""
collect_evidence() {
  mkdir -p "$GATE_DIR"
  if [ -n "$TCB" ] && [ -f "$TCB/source-versions.txt" ]; then
    cp -f "$TCB/source-versions.txt" "$GATE_DIR/"
  fi
  if [ -n "$TCB" ] && [ -f "$TCB/build.log" ]; then
    tail -c 8000000 "$TCB/build.log" > "$GATE_DIR/build.log.tail"
  fi
  return 0
}
trap collect_evidence EXIT

# ── ① 选择构建仓（main 使用配置分支或 SHA，不自动联调）──
TCB_CLONE_REF="$TCB_BRANCH"
PINS=$(python3 "$PR_SRC/.github/ci/resolve_versions.py" pins "$TRACK")
TCB_PIN=$(awk '$1 == "linx-toolchain-build" {print $2, $3}' <<< "$PINS")
if [ -n "$TCB_PIN" ]; then
  read -r pinned_branch pinned_sha <<< "$TCB_PIN"
  [ "$pinned_branch" = "$TCB_BRANCH" ] \
    || fail "构建仓版本锁与构建线不一致"
fi
TCB="$WORK_ROOT/toolchain-build"
rm -rf "$TCB"
if [ -n "$TCB_PIN" ]; then
  git init -q "$TCB"
  bash "$CI_GIT_RETRY_SCRIPT" -C "$TCB" fetch --depth 1 "$TCB_URL" "$pinned_sha"
  git -C "$TCB" checkout -q --detach FETCH_HEAD
  [ "$(git -C "$TCB" rev-parse HEAD)" = "$pinned_sha" ] || fail "构建仓 SHA 不一致"
else
  bash "$CI_GIT_RETRY_SCRIPT" clone --depth 1 -b "$TCB_CLONE_REF" "$TCB_URL" "$TCB"
fi
cd "$TCB"

# ── ①b 保留 init-src 的组件来源，只调整下载行为 ──
# LLVM 已由工作流按 pre-check 的 SHA 检出，无需再从上游更新或克隆。
init_script=scripts/init-src.sh
fetch_line='git -C "${dir}" fetch --prune origin "${branch}"'
clone_line='git clone --branch "${branch}" --single-branch "${url}" "${dir}"'
for line in "$fetch_line" "$clone_line"; do
  grep -Fxq "    $line" "$init_script" \
    || fail "init-src.sh 的 Git 命令已变更，请核对浅拉取和重试补丁"
done
grep -q '^sync_repo "llvm-project" ' "$init_script" \
  || fail "init-src.sh 的 LLVM 初始化命令已变更，请核对 PR 源码复用逻辑"
sed -i \
  -e '/^sync_repo "llvm-project" /d' \
  -e 's|^    git -C "${dir}" fetch --prune origin "${branch}"$|    bash "$CI_GIT_RETRY_SCRIPT" -C "${dir}" fetch --depth 1 --prune origin "${branch}"|' \
  -e 's|^    git clone --branch "${branch}" --single-branch "${url}" "${dir}"$|    bash "$CI_GIT_RETRY_SCRIPT" clone --depth 1 --branch "${branch}" --single-branch "${url}" "${dir}"|' \
  "$init_script"

# ── ② 注入已检出的 LLVM 源码，初始化其余组件 ──
seed_pr_tree() {
  rm -rf "$TCB/src/llvm-project"
  mkdir -p "$TCB/src"
  # 优先用硬链接复用文件；硬链接失败时回退到完整复制。
  if ! cp -al "$PR_SRC" "$TCB/src/llvm-project" 2>/dev/null; then
    log "硬链拷贝不可用（跨文件系统），回退全量拷贝"
    rm -rf "$TCB/src/llvm-project"
    cp -a "$PR_SRC" "$TCB/src/llvm-project"
  fi
}
seed_pr_tree
make init-src 2>&1 | tee build.log
injected="$(git -C "$TCB/src/llvm-project" rev-parse HEAD 2>/dev/null || true)"
[ "$injected" = "$PR_SHA" ] || fail "PR 注入校验失败：src/llvm-project=$injected，期望=$PR_SHA"
log "PR 注入校验通过：src/llvm-project @ $injected"

# ── ③ 校验固定配套仓 ──
for c in musl jemalloc linux-linxisa Linx-TileOP-API; do
  read -r branch sha <<< "$(awk -v repo="$c" '$1 == repo {print $2, $3}' <<< "$PINS")"
  if [ -n "$sha" ]; then
    [ "$(git -C "src/$c" branch --show-current)" = "$branch" ] || fail "$c 配套分支不一致"
    if [ "$(git -C "src/$c" rev-parse HEAD)" != "$sha" ]; then
      bash "$CI_GIT_RETRY_SCRIPT" -C "src/$c" fetch --depth 1 origin "$sha"
      git -C "src/$c" checkout -q --detach FETCH_HEAD
    fi
    [ "$(git -C "src/$c" rev-parse HEAD)" = "$sha" ] || fail "$c SHA 不一致"
  fi
done

# ── ④ 记录六个源码仓实际检出的 SHA，供产物校验和复现 ──
{
  printf 'linx-toolchain-build '; git rev-parse HEAD
  for c in llvm-project musl jemalloc linux-linxisa Linx-TileOP-API; do
    printf '%s ' "$c"; git -C "src/$c" rev-parse HEAD
  done
} > source-versions.txt
cat source-versions.txt

# ── ⑤ 整链编译和打包 ──
# 通过构建仓的 LLVM_CMAKE_FLAGS 使用 lld 并限制并行链接任务数。
LINK_PROTECT="-DLLVM_USE_LINKER=lld -DLLVM_PARALLEL_LINK_JOBS=${LINK_JOBS}"
export LLVM_CMAKE_FLAGS="$LINK_PROTECT"
log "链接保护：$LINK_PROTECT"
make WITH_TARGET="$WITH_TARGET" ENABLE_CCACHE=on THREADS="$JOBS" \
     LLVM_CMAKE_FLAGS="$LINK_PROTECT" 2>&1 | tee -a build.log
make package 2>&1 | tee -a build.log

OUT="$TCB/output/linx_blockisa_llvm_musl"
COMPILER_DIR="$OUT/bin"
TAR="$TCB/output/linx_blockisa_llvm_musl.tar.gz"
[ -f "$TAR" ] || fail "make package 未产出 linx_blockisa_llvm_musl.tar.gz"

# ── ⑥ 工具链安装树自检 ──
ver="$("$COMPILER_DIR/clang" --version 2>&1 || true)"
printf '%s\n' "$ver" | head -3
if ! printf '%s' "$ver" | grep -q "$CLANG_TRIPLE" \
   && ! "$COMPILER_DIR/clang" -dumpmachine 2>/dev/null | grep -q "$CLANG_TRIPLE"; then
  fail "clang 自检失败：--version 与 -dumpmachine 均未包含 $CLANG_TRIPLE"
fi
"$COMPILER_DIR/ld.lld" --version || fail "ld.lld --version 执行失败"
if ldd "$COMPILER_DIR/ld.lld" 2>/dev/null | grep -i 'not found'; then
  fail "ldd 检出缺失宿主动态库"
fi
rdir="$("$COMPILER_DIR/clang" -print-resource-dir)"
rev_file="$rdir/include/tileop-api/common/pto_tileop_api_revision.hpp"
[ -f "$rev_file" ] || fail "resource-dir 缺少 TileOP revision 头：$rev_file"
# 模式必须尾随空格锚定：头文件里还有同前缀的 include-guard
# `#define PTO_TILEOP_API_REVISION_HPP`（$3 为空）与 `..._REVISION_IS_EXACT`，
# 单纯匹配前缀可能取到错误的宏。
tileop_rev="$(awk '/^#define PTO_TILEOP_API_REVISION /{print $3}' "$rev_file" | head -1 | tr -d '"')"
tileop_expected="$(awk '$1=="Linx-TileOP-API"{print $2}' source-versions.txt | head -1)"
if [ -z "$tileop_rev" ] || [ -z "$tileop_expected" ]; then
  fail "TileOP revision 读取为空（安装树=$tileop_rev 源码=$tileop_expected）"
fi
if [ "$tileop_rev" != "$tileop_expected" ] \
   && [[ "$tileop_expected" != "$tileop_rev"* ]] \
   && [[ "$tileop_rev" != "$tileop_expected"* ]]; then
  fail "PTO_TILEOP_API_REVISION 不一致：安装树=$tileop_rev，源码=$tileop_expected"
fi
log "工具链自检 4/4 通过（Target=$CLANG_TRIPLE，PTO_TILEOP_API_REVISION=$tileop_rev）"

# ── ⑦ 准备下游验证用的工具链包和排障记录 ──
mkdir -p "$GATE_DIR"
cp -f "$TAR" "$GATE_DIR/"
collect_evidence
if [ -n "${GITHUB_OUTPUT:-}" ]; then
  checksum=$(sha256sum "$TAR")
  printf 'tcb-sha=%s\npackage-sha=%s\n' "$(git rev-parse HEAD)" "${checksum%% *}" >> "$GITHUB_OUTPUT"
fi
log "门禁 Job 2A（build-toolchain）全部通过；产物见 gate-artifacts/（tar.gz + source-versions.txt + build.log.tail）"
