#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
readonly upstream="https://github.com/iPlug2/iPlug2.git"
readonly commit="$(<"${repo_root}/dependencies/iplug2.commit")"
destination="${1:-${repo_root}/.deps/iPlug2}"

if [[ -d "${destination}/.git" ]]; then
  origin="$(git -C "${destination}" remote get-url origin 2>/dev/null || true)"
  current="$(git -C "${destination}" rev-parse HEAD 2>/dev/null || true)"
  if [[ "${origin}" == "${upstream}" && "${current}" == "${commit}" ]]; then
    printf 'iPlug2 is already pinned at %s\n' "${commit}"
    printf 'Set IPLUG2_DIR=%q to use this checkout.\n' "${destination}"
    exit 0
  fi

  printf 'Refusing to replace the existing checkout at %s\n' "${destination}" >&2
  printf 'Use a new destination or remove it after preserving any local changes.\n' >&2
  exit 1
fi

if [[ -e "${destination}" ]]; then
  printf 'Destination exists and is not an iPlug2 checkout: %s\n' "${destination}" >&2
  exit 1
fi

mkdir -p "$(dirname "${destination}")"
temporary="$(mktemp -d "${destination}.tmp.XXXXXX")"
cleanup() {
  if [[ -n "${temporary}" && -d "${temporary}" ]]; then
    rm -rf "${temporary}"
  fi
}
trap cleanup EXIT

git clone --filter=blob:none --no-checkout "${upstream}" "${temporary}"
git -C "${temporary}" fetch --depth 1 origin "${commit}"
git -C "${temporary}" checkout --detach "${commit}"
mv "${temporary}" "${destination}"
temporary=""

printf 'Checked out iPlug2 at %s\n' "${commit}"
printf 'Set IPLUG2_DIR=%q to use this checkout.\n' "${destination}"
