#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
[[ $# == 2 || $# == 3 ]] || { echo "usage: $0 NEW_OUTPUT MIB|12608+[LINUX_MIB] [RECOVERY.img]"; exit 2; }
here=$(dirname "$(realpath -e "$0")")
repo=$(realpath -e "$here/../..")
w=$(realpath -m "$1")
fox=()
[[ $# == 2 ]] || fox=("$(realpath -e "$3")")
[[ -n $1 && ! -e $w && ! -L $1 && $w != *' '* && $w/ != "$repo/"* ]]
ack=$(realpath -e "${ACK_ROOT:-$repo/../kernel-sources/ack-5.10}")
jobs=${JOBS:-12}
[[ $jobs =~ ^[1-9][0-9]*$ ]]
ACK_ROOT="$ack" bash "$repo/tools/prepare-build.sh" fki "$w/src"
python3 -IB "$here/project.py" "$w/src" "$2" "${fox[@]}"
mkdir "$w/out"
cd "$w"
src=$w/src
nice -n 12 bwrap --ro-bind /usr /usr --ro-bind /etc /etc --symlink usr/bin /bin \
    --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/sbin /sbin \
    --proc /proc --dev /dev --tmpfs /tmp --dir /tmp/home --ro-bind /sys /sys \
    --unshare-net --unshare-pid --die-with-parent --ro-bind "$ack" "$ack" \
    --bind "$src" "$src" --bind "$w/out" "$w/out" --chdir "$src" \
    /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin HOME=/tmp/home LC_ALL=C.UTF-8 \
    SOURCE_DATE_EPOCH="$(cat src/source-epoch)" OUT_DIR="$w/out" \
    BUILD_CONFIG=common/build.config.gki.aarch64 KMI_SYMBOL_LIST_STRICT_MODE=1 \
    bash -ec 'sha256sum -c toolchain.sha256; bash build/build.sh -j"$1"' fit "$jobs" \
    >compile.log 2>&1 || { tail -18 compile.log; exit 1; }
grep -aq 'FKI_FOX1 early=' out/dist/Image
grep -w fki_fox_claim out/common/Module.symvers
sha256sum out/dist/{Image,vmlinux.symvers,vmlinux} out/common/{.config,Module.symvers} >kernel.sha256
printf '%s\n' "${2%%+*}" > exclusive-mib
if [[ $2 == *+* ]]; then
    grep -aq 'FKI_FOX1 lean free_mib=' out/dist/Image
    linux=${2#*+}
    printf '%s\n' "${linux:-2048}" > exclusive-lean
fi
[[ ${#fox[@]} == 0 ]] || python3 -IB "$here/fox.py" "${fox[0]}" > fox-ramdisk
cat kernel.sha256
