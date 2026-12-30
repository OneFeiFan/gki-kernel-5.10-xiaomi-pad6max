#!/usr/bin/env bash
# Export only the complete, already projected FKI source for native REC.
set -euo pipefail
umask 077
fail() { echo "$*" >&2; exit 1; }
usage() { fail "Usage: $0 --check | fki NEW_ACK_DIR/src"; }
case "$#:${1:-}" in 1:--check|2:fki) ;; *) usage;; esac
[[ ${YUDI_FROM_PATCHES:-0} == 0 && ${YUDI_FIXES:-0} == 0 ]] || fail "Use the recorded FKI source directly."
repo=$(cd "$(dirname "$(realpath -e "$0")")/.." && pwd)
caller=$PWD
cd "$repo"
rev=$(git rev-parse HEAD)
tree=$(git rev-parse "$rev:source")
[[ $tree == 509b5da331751eb8011e78de4034c5aadc310d9b ]] || fail "Unexpected FKI source tree."
changes=$(git status --porcelain=v1 --untracked-files=all -- source)
[[ -z $changes ]] || fail "Uncommitted kernel sources."
fit=$repo/patches/rec-fit
printf '%s  %s\n' 76a98318b2afe229e727c3bea253eea5aefc6b3a39fb5cec5f651a53a4f6a4ef "$fit/fit.json" \
  14d993f2f53f2aca83c336ce99d3124a22b4122d84229fc7c21cb07d56bffddc "$fit/kernel.sha256" | sha256sum --quiet -c -
if [[ $1 == --check ]]; then
    echo "YUDI_FKI_SOURCE $tree"
    exit 0
fi

cd "$caller"
ack=$(realpath -e "${ACK_ROOT:-$repo/../kernel-sources/ack-5.10}")
[[ -n $2 && ! -L $2 ]] || usage
target=$(realpath -m -- "$2")
parent=$(dirname -- "$target")
[[ $target == */src && $parent != "$repo" && $parent/ != "$repo/"* &&
   $target != *[[:space:]]* && ! -e $target && ! -L $target ]] || usage
for name in fit.json out; do
    [[ ! -e "$parent/$name" && ! -L "$parent/$name" ]] || fail "Use a fresh ACK directory."
done
for name in build/build.sh build/_setup_env.sh prebuilts prebuilts-master/clang/host/linux-x86/clang-r416183b/bin/clang tools; do
    [[ -e "$ack/$name" ]] || fail "Missing ACK input $name"
done
mkdir -p -- "$parent"
mkdir -- "$target"
cd "$target"
mkdir common
git -C "$repo" archive "$tree" | tar -xf - -C common
: > common/.scmversion
cp -a "$(realpath -e "$ack/build")" build
for name in prebuilts prebuilts-master tools; do ln -s "$(realpath -e "$ack/$name")" "$name"; done
# Exported common/ has no .git. Keep the epoch used for the tablet kernel.
test -f build/_setup_env.sh && test ! -L build/_setup_env.sh || fail "Invalid ACK environment"
grep -Fx 'export SOURCE_DATE_EPOCH=$(git -C ${ROOT_DIR}/${KERNEL_DIR} log -1 --pretty=%ct)' build/_setup_env.sh >/dev/null
sed -i 's/^export SOURCE_DATE_EPOCH=.*/export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:?Set an explicit source date for this release archive}/' build/_setup_env.sh
sha256sum -c "$fit/toolchain.sha256"
cp "$fit/toolchain.sha256" toolchain.sha256
printf '%s\n' "$rev" > SOURCE-REVISION
printf '%s\n' "$tree" > source-tree
printf '%s\n' 1796832828 > source-epoch
# Preserve the original projection receipt for the module builder. Publish last.
(set -C; cat "$fit/fit.json" > "$parent/fit.json")
echo "YUDI_FKI_PREPARED $tree"
