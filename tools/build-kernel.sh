#!/usr/bin/env bash
# Reproducible Android and FKI builds in a private mount namespace.
set -euo pipefail
usage() {
    echo "Usage: $0 [--check] [--from-patches|--fixes] {android|fki|android-r17} NEW_DIRECTORY [REVISION]" >&2
    exit 2
}
check=0
replay=0
fixes=0
while [[ ${1:-} == --* ]]; do
    case $1 in
        --check) check=1 ;;
        --from-patches) replay=1 ;;
        --fixes) replay=1; fixes=1 ;;
        *) usage ;;
    esac
    shift
done
[[ $# == 2 || $# == 3 ]] && [[ -n $2 ]] || usage
profile=$1
if [[ $fixes == 1 && ( $profile == android-r17 || $# != 2 ) ]]; then usage; fi
case $profile in
    android|android-r17)
        [[ $profile != android-r17 || $# == 2 ]] || usage
        src=/home/test/kernel-sources/r17-root
        out=/home/test/kernel-sources/out-r17
        tc=/home/test/kernel-sources/extracted
        ;;
    fki)
        src=/home/test/projects/yudi-gki/rebuild-fki-20261212-2332/src
        out=/home/test/projects/yudi-gki/rebuild-fki-20261212-2332/build-out
        tc=/home/test/projects/yudi-gki/Droidspaces_GKI_Buildin_Local
        ;;
    *) usage ;;
esac
jobs=${JOBS:-12}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || usage
repo=$(cd "$(dirname "$(realpath "$0")")/.." && pwd -P)
ack=$(realpath -e -- "${ACK_ROOT:-$repo/../kernel-sources/ack-5.10}")
dest=$(realpath -m -- "$2")
if [[ -e $2 || -L $2 || "$dest/" == "$repo/"* || "$dest/" == "$ack/"* ]]; then
    echo "Use a new build directory outside the repository and ACK_ROOT." >&2
    exit 2
fi
command -v bwrap >/dev/null || { echo "Install bubblewrap to build." >&2; exit 1; }
mkdir -m 700 -- "$dest"
cd "$dest"
mkdir out
python3 -B "$repo/tools/ack.py" check "$ack" | tee ack.log
sandbox=(bwrap --ro-bind /usr /usr --ro-bind /etc /etc --symlink usr/bin /bin
    --symlink usr/lib /lib --symlink usr/lib64 /lib64 --symlink usr/sbin /sbin
    --proc /proc --dev /dev --tmpfs /tmp --dir /tmp/home --ro-bind /sys /sys
    --unshare-net --unshare-pid --die-with-parent --ro-bind "$ack" "$tc")
clean=(/usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin HOME=/tmp/home LC_ALL=C.UTF-8)
base_mount=()
if [[ $replay == 1 && -n ${ACK_GIT:-} ]]; then
    base_mount=(--ro-bind "$(git -C "$ACK_GIT" rev-parse --absolute-git-dir)" /ack-git)
fi
"${sandbox[@]}" "${base_mount[@]}" --ro-bind "$repo" /repo --bind "$dest" /export --chdir /export \
    "${clean[@]}" GIT_OPTIONAL_LOCKS=0 ACK_ROOT="$tc" YUDI_FROM_PATCHES="$replay" YUDI_FIXES="$fixes" \
    /repo/tools/prepare-build.sh "$profile" /export/src "${@:3}" | tee prepare.log
rev=$(<src/SOURCE-REVISION)
epoch=$(<src/source-epoch)
printf '%s\n' "profile=$profile" "commit=$rev" "tree=$(<src/source-tree)" \
    "source=$src" "output=$out" "toolchain=$tc" "epoch=$epoch" "jobs=$jobs" "from_patches=$replay" | tee build.inputs
printf 'fixes=%s\n' "$fixes" | tee -a build.inputs
sandbox+=(--bind "$dest/src" "$src" --bind "$dest/out" "$out" --chdir "$src")

if [[ $profile == android-r17 ]]; then
    # r17 recorded wall time separately for cpio and each tar member.
    # Overlay only the two packaging scripts. Leave exported sources intact.
    mkdir timestamps
    cp "$repo"/tools/repro/r17-{times.py,kheaders.tsv} timestamps/
    sed '1a export KBUILD_BUILD_TIMESTAMP="@1793510027"' \
        src/common/usr/gen_initramfs.sh > timestamps/gen_initramfs.sh
    sed -e '/^find \$cpio_dir -printf/i /usr/bin/python3 -B /timestamps/r17-times.py "$cpio_dir"' \
        -e 's/    tar "${KBUILD_BUILD_TIMESTAMP:+--mtime=$KBUILD_BUILD_TIMESTAMP}"/    tar/' \
        src/common/kernel/gen_kheaders.sh > timestamps/gen_kheaders.sh
    chmod +x timestamps/gen_*.sh
    sha256sum timestamps/* > timestamps.sha256
    sandbox+=(--ro-bind "$dest/timestamps" /timestamps
        --ro-bind "$dest/timestamps/gen_initramfs.sh" "$src/common/usr/gen_initramfs.sh"
        --ro-bind "$dest/timestamps/gen_kheaders.sh" "$src/common/kernel/gen_kheaders.sh")
fi

"${sandbox[@]}" "${clean[@]}" SOURCE_DATE_EPOCH="$epoch" OUT_DIR="$out" \
    bash -ec '
        test ! -e /repo
        test ! -e /export
        test -z "$(ls -A "$OUT_DIR")"
        cat /proc/self/mountinfo > mounts.txt
        sha256sum -c toolchain.sha256
        if [[ $1 == 1 ]]; then
            export BUILD_CONFIG=common/build.config.gki.aarch64
            source build/_setup_env.sh
            test "$KERNEL_DIR" = common
            test "$(/usr/bin/date -d "$KBUILD_BUILD_TIMESTAMP" +%s)" = "$SOURCE_DATE_EPOCH"
            printf "ACK timestamp %s\nACK output %s\n" "$KBUILD_BUILD_TIMESTAMP" "$OUT_DIR"
            clang -print-resource-dir
            exit 0
        fi
        BUILD_CONFIG=common/build.config.gki.aarch64 KMI_SYMBOL_LIST_STRICT_MODE=1 \
            bash build/build.sh -j"$2"
    ' build "$check" "$jobs" 2>&1 | tee build.log
if [[ $check == 1 ]]; then echo "Inputs checked. No compilation requested."; exit 0; fi

sha256sum out/dist/{Image,vmlinux,vmlinux.symvers} out/common/.config | tee outputs.sha256
if [[ $profile == android-r17 ]]; then
    sha256sum -c "$repo/tools/repro/android-r17.sha256"
elif [[ $fixes == 0 && $profile == fki && $rev == 82bdfaa2874b02ff07b61e857a7db7f73cc58c2d ]]; then
    sha256sum -c "$repo/tools/repro/fki-pre2.sha256"
fi

if [[ $replay == 1 ]]; then
    python3 -B "$repo/tools/check_patch_build.py" "${profile%-r17}" "$dest/out" | tee gates.log
fi
