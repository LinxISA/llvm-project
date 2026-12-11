#!/usr/bin/env bash
# Retry source transfers without rerunning checkout, compilation, or packaging.
set -euo pipefail

# Clone into a sibling temporary directory so an interrupted transfer never
# leaves a partial repository at the final path.
clone_target=
clone_tmp=
if [[ ${1:-} == clone ]]; then
  clone_target=${@: -1}
  if [[ -e "$clone_target" || -L "$clone_target" ]]; then
    printf '::error::Clone destination already exists: %s\n' "$clone_target" >&2
    exit 1
  fi
  set -- "${@:1:$#-1}"
  trap 'if [[ -n "$clone_tmp" ]]; then rm -rf -- "$clone_tmp"; fi' EXIT
fi

max_attempts=10
delay=10
for ((attempt = 1; attempt <= max_attempts; attempt++)); do
  args=("$@")
  if [[ -n "$clone_target" ]]; then
    clone_tmp=$(mktemp -d -- "$clone_target.partial.XXXXXXXX")
    args+=("$clone_tmp")
  fi
  if GIT_TERMINAL_PROMPT=0 timeout --kill-after=5s 15m git "${args[@]}"; then
    if [[ -n "$clone_tmp" ]]; then
      mv -T -- "$clone_tmp" "$clone_target"
      clone_tmp=
    fi
    exit 0
  else
    status=$?
  fi
  if [[ -n "$clone_tmp" ]]; then
    rm -rf -- "$clone_tmp"
    clone_tmp=
  fi
  if (( attempt == max_attempts )); then
    printf '::error::Git transfer failed after %d attempts (exit %d).\n' "$max_attempts" "$status" >&2
    exit "$status"
  fi
  printf '::warning::Git transfer attempt %d/%d failed (exit %d); retrying in %ds.\n' \
    "$attempt" "$max_attempts" "$status" "$delay" >&2
  sleep "$delay"
  delay=$((delay * 2))
done
