#!/usr/bin/env bash
# Compare the committed FKI tree with Android plus the FKI patch.
set -euo pipefail
if (( $# > 2 )); then
    echo "Usage: $0 [ANDROID_REF] [FKI_REF]" >&2
    exit 2
fi
cd "$(dirname "$(realpath "$0")")/.."
resolve() {
    local ref=$1
    git rev-parse --verify --quiet --end-of-options "$ref^{commit}" ||
        git rev-parse --verify --end-of-options "refs/remotes/origin/$ref^{commit}"
}
base=$(resolve "${1:-pad6max}")
host=$(resolve "${2:-codex/yudi-fki-5.10.272}")
expected=$(git rev-parse "$host:source")
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/index" "$tmp/index.lock"; rmdir -- "$tmp"' EXIT
export GIT_INDEX_FILE="$tmp/index"
git read-tree "$base:source"
git show "$host:patches/yudi-fki-gki-5.10.272.patch" |
    git apply --cached --whitespace=nowarn -
actual=$(git write-tree)
printf 'Android %s\nFKI     %s\nPatched %s\nExpected %s\n' "$base" "$host" "$actual" "$expected"
if [[ "$actual" != "$expected" ]]; then
    git diff --stat "$expected" "$actual"
    echo 'FKI sources diverge from the selected base plus the FKI patch.' >&2
    exit 1
fi
echo 'OK: FKI is exactly the selected Android source plus the FKI patch.'
