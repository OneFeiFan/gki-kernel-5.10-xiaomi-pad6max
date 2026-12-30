#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Rebuild the measured FKI in a fresh output, never in an existing ACK tree.
set -euo pipefail
umask 077
fail() { echo "$*" >&2; exit 1; }
[[ $# == 2 ]] || fail "Usage: ACK_ROOT=... bash $0 INTEGRATION NEW_DIRECTORY"
repo=$(cd "$(dirname "$(realpath -e "$0")")/.." && pwd)
integration=$(realpath -e "$1")
ack=$(realpath -e "${ACK_ROOT:-$repo/../kernel-sources/ack-5.10}")
[[ -n $2 && ! -L $2 && ! -e $2 ]] || fail "Choose a new output."
dest=$(realpath -m -- "$2")
[[ $dest/ != "$ack/"* && $dest/ != "$repo/"* && $dest != *[[:space:]]* ]] || fail "Use a separate output path without whitespace."
fit=tools/boot-menu/memory/fit
[[ -f $integration/$fit/kernel.sh && -f $integration/$fit/host.py ]] || fail "Missing integration recipe."
# Embedded path in CONFIG_UNUSED_KSYMS_WHITELIST, DWARF and build ID.
# The host directory with this spelling is never an input.
root=/home/test/projects/yudi-macos-xnu
virtual=$root/out/rec-memory-fit-1228/ack
mkdir -p -- "$(dirname "$dest")"
mkdir -- "$dest"
ACK_ROOT=$ack bash "$repo/tools/prepare-build.sh" fki "$dest/src"
bwrap --die-with-parent --unshare-net --unshare-pid --clearenv \
    --ro-bind /usr /usr --ro-bind /etc /etc --ro-bind /sys /sys \
    --symlink usr/bin /bin --symlink usr/sbin /sbin --symlink usr/lib /lib --symlink usr/lib64 /lib64 \
    --dev /dev --proc /proc --tmpfs /tmp --dir /tmp/home \
    --setenv PATH /usr/bin:/usr/sbin:/bin --setenv HOME /tmp/home --setenv LC_ALL C.UTF-8 \
    --setenv JOBS "${JOBS:-8}" --ro-bind "$ack" "$ack" \
    --ro-bind "$integration/$fit" "$root/$fit" --bind "$dest" "$virtual" \
    --chdir "$root" bash "$fit/kernel.sh" "$virtual"
# The generated links refer to the private mount namespace. Do not let
# subsequent commands on the host accidentally resolve a previous checkout.
common=$dest/out/common
[[ -L $common/source && $(readlink "$common/source") == "$virtual/src/common" ]]
[[ -f $common/Makefile && ! -L $common/Makefile ]]
grep -Fxq "include $virtual/src/common/Makefile" "$common/Makefile"
ln -sfnT ../../src/common "$common/source"
[[ $(realpath -e "$common/source") == "$dest/src/common" ]]
printf '%s\n' '$(error Isolated FKI output. Use the integration module builder)' >"$common/Makefile"
(cd "$dest" && sha256sum -c "$repo/patches/rec-fit/kernel.sha256")
printf 'FKI_EXACT %s\n' "$dest"
