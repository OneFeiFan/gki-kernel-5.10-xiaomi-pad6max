#!/usr/bin/env bash
# Prepare a fresh, disposable ACK build root. Never build inside a checkout.
set -euo pipefail
usage() {
    echo "Usage: $0 {android|android-r17|fki} NEW_DIRECTORY [REVISION]" >&2
    exit 2
}
[[ $# == 2 || $# == 3 ]] || usage
[[ -n $2 ]] || usage
repo=$(cd "$(dirname "$(realpath "$0")")/.." && pwd)
ack=$(realpath -e "${ACK_ROOT:-$repo/../kernel-sources/ack-5.10}")
requested=$1
fixes=${YUDI_FIXES:-0}
if [[ $fixes == 1 && ( ${YUDI_FROM_PATCHES:-0} != 1 || $1 == android-r17 || $# != 2 ) ]]; then usage; fi
case $1 in
    android)
        default=pad6max
        if [[ ${YUDI_FROM_PATCHES:-0} == 1 ]]; then default=3ab5ff9b73489062ddcd7dc284e972aa6510c2b1; fi
        ;;
    android-r17)
        [[ $# == 2 ]] || usage
        requested=android
        default=3ab5ff9b73489062ddcd7dc284e972aa6510c2b1
        ;;
    fki) default=82bdfaa2874b02ff07b61e857a7db7f73cc58c2d ;;
    *) usage ;;
esac
rev=$(git -C "$repo" rev-parse --verify --end-of-options "${3:-$default}^{commit}")
tree=$(git -C "$repo" rev-parse --verify "$rev:source")
if [[ $rev == "$(git -C "$repo" rev-parse HEAD)" && -n $(git -C "$repo" status --porcelain -- source/) ]]; then
    echo "source/ has local changes. This command exports commits only." >&2
    exit 1
fi
mode=android
if git -C "$repo" show "$tree:arch/arm64/configs/gki_defconfig" | grep -x 'CONFIG_FKI=y' >/dev/null; then
    mode=fki
fi
[[ $mode == "$requested" ]] || { echo "Revision is for $mode, requested $1" >&2; exit 1; }
for f in build/build.sh build/_setup_env.sh prebuilts prebuilts-master/clang/host/linux-x86/clang-r416183b/bin/clang tools; do
    [[ -e "$ack/$f" ]] || { echo "Missing $ack/$f" >&2; exit 1; }
done
epoch=$(git -C "$repo" log -1 --format=%ct "$rev")
if [[ $1 == android-r17 ]]; then
    epoch=1793510026
elif [[ $rev == 82bdfaa2874b02ff07b61e857a7db7f73cc58c2d ]]; then
    epoch=1796832828
fi
dest=$(realpath -m -- "$2")
[[ $dest != *[[:space:]]* && "$dest/" != "$repo/"* && ! -L "$2" ]] || {
    echo 'Use a new path outside the repository without spaces or a symlink.' >&2
    exit 2
}
mkdir -- "$dest"
cd "$dest"
if [[ ${YUDI_FROM_PATCHES:-0} == 1 ]]; then
    extra=()
    if [[ $fixes == 1 ]]; then
        extra+=(--fixes)
        read -r tree epoch < <(python3 -B -c '
import json, sys
m = json.load(open(sys.argv[1]))
print(m["trees"][sys.argv[2]], m["epoch"])' "$repo/patches/fixes/series.json" "$mode")
    fi
    if [[ -d /ack-git ]]; then extra+=(--ack-repo /ack-git); fi
    python3 -B "$repo/tools/patch_series.py" "$mode" "${extra[@]}" \
        --expect-tree "$tree" --export "$dest/common"
else
    mkdir common
    git -C "$repo" archive "$tree" | tar -xf - -C common
fi
: > common/.scmversion
cp -a "$(realpath -e "$ack/build")" build
for f in prebuilts prebuilts-master tools; do ln -s "$(realpath -e "$ack/$f")" "$f"; done
# ACK derives the timestamp from git inside common/. An exported tree has no .git.
grep -Fx 'export SOURCE_DATE_EPOCH=$(git -C ${ROOT_DIR}/${KERNEL_DIR} log -1 --pretty=%ct)' build/_setup_env.sh >/dev/null ||
    { echo "Unexpected ACK _setup_env.sh, check SOURCE_DATE_EPOCH" >&2; exit 1; }
sed -i 's/^export SOURCE_DATE_EPOCH=.*/export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:?Set an explicit source date for this release archive}/' build/_setup_env.sh
printf '%s\n' "$rev" > SOURCE-REVISION
printf '%s\n' "$tree" > source-tree
printf '%s\n' "$epoch" > source-epoch
sha256sum build/build.sh build/_setup_env.sh prebuilts-master/clang/host/linux-x86/clang-r416183b/bin/clang-12 > toolchain.sha256
printf 'Prepared %s %s in %s\n' "$mode" "$rev" "$dest"
