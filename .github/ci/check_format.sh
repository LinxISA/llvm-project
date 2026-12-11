#!/usr/bin/env bash
# pre-check 的增量 C/C++ 格式检查。PR 使用事件指定的 base SHA，只检查变更行；
# 手动触发未提供比较基准时跳过。git-clang-format 随被测源码检出，
# clang-format 由工作流安装；脚本也支持用 CLANG_FORMAT_BINARY 指定可执行文件。
set -euo pipefail

cd "${GITHUB_WORKSPACE:-$(pwd)}"
fail() { printf '::error::%s\n' "$*"; exit 1; }

GCF="clang/tools/clang-format/git-clang-format"
[ -f "$GCF" ] || fail "未找到 $GCF（仓内自带脚本缺失）"
FORMATTER_ARGS=()
if [ -n "${CLANG_FORMAT_BINARY:-}" ]; then
  FORMATTER_ARGS=(--binary "$CLANG_FORMAT_BINARY")
fi
command -v "${CLANG_FORMAT_BINARY:-clang-format}" >/dev/null 2>&1 \
  || fail "${CLANG_FORMAT_BINARY:-clang-format} 未安装"

# ① 定位格式检查基线 commit
BASE=""
if [ -n "${PR_BASE_SHA:-}" ] && [ "$PR_BASE_SHA" != "null" ]; then
  if git cat-file -e "${PR_BASE_SHA}^{commit}" 2>/dev/null; then
    BASE="$PR_BASE_SHA"
  elif git fetch --depth=1 origin "$PR_BASE_SHA" >/dev/null 2>&1 \
       && git cat-file -e "${PR_BASE_SHA}^{commit}" 2>/dev/null; then
    BASE="$PR_BASE_SHA"
  fi
fi
if [ -z "$BASE" ]; then
  if [ "${GITHUB_EVENT_NAME:-}" = pull_request ] || [ -n "${PR_BASE_SHA:-}" ]; then
    fail "无法取得本次 PR 的固定格式检查基准"
  fi
  printf '::warning::无法定位格式检查基线（非 PR 触发），跳过格式检查\n'
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    printf '格式检查：手动运行未提供比较基准，已跳过。\n' >> "$GITHUB_STEP_SUMMARY"
  fi
  exit 0
fi
echo "[format] baseline = $BASE"

# ② 用 --style=file 按源码树中的 .clang-format 生成增量格式 diff
status=0
out="$(python3 "$GCF" "${FORMATTER_ARGS[@]}" --diff --style=file "$BASE" -- 2>&1)" || status=$?
printf '%s\n' "$out"
if [ "$status" -gt 1 ]; then fail "git-clang-format 执行失败（退出码 $status）"; fi

if [ "$status" -eq 0 ] && printf '%s' "$out" | grep -qxF \
     -e 'no modified files to format' \
     -e 'clang-format did not modify any files'; then
  echo "[format] 通过（无需修改的增量代码）"
  exit 0
fi

fail "本次 PR 修改的 C/C++ 代码存在不符合 .clang-format 的增量，请按上方 diff 修复后重新推送"
