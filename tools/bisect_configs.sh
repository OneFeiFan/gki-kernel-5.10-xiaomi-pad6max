#!/usr/bin/env bash
# Test each config group in a fresh export. Never reset the source checkout.
set -euo pipefail
[[ $# -ge 1 && $# -le 2 ]] || { echo "Usage: $0 NEW_DIRECTORY [VENDOR_MODULE_DIR]" >&2; exit 2; }
tools=$(dirname "$(realpath "$0")")
modules=$(realpath -e "${2:-$tools/../../kernel-sources/work/images/vendor_boot/root/lib/modules}")
for name in binder_gki qcom_glink_smem; do
  [[ -r "$modules/$name.ko" ]] || { echo "Missing $modules/$name.ko" >&2; exit 2; }
done
"$tools/prepare-build.sh" android "$1"
cd "$1"
export SOURCE_DATE_EPOCH=$(cat source-epoch)
export BUILD_CONFIG=common/build.config.gki.aarch64
cp common/arch/arm64/configs/gki_defconfig original.defconfig
result=$PWD/bisect-result.txt
run_variant() (
  name=$1
  shift
  echo "########## variant $name ##########" >> "$result"
  cp original.defconfig common/arch/arm64/configs/gki_defconfig
  for c in "$@"; do
    common/scripts/config --file common/arch/arm64/configs/gki_defconfig --enable "$c"
  done
  export OUT_DIR=$PWD/out-v-$name
  if ! bash build/build.sh -j"${JOBS:-8}" >"build-v-$name.log" 2>&1; then
    echo "Build failed. See build-v-$name.log" | tee -a "$result" >&2
    exit 1
  fi
  for m in binder_gki qcom_glink_smem; do
    python3 "$tools/crc_check.py" "$modules/$m.ko" "$OUT_DIR/dist/vmlinux.symvers" >> "$result" 2>&1 ||
      echo "CRC check failed for $m" >> "$result"
  done
)

run_variant base
run_variant cgrp CONFIG_CGROUP_DEVICE CONFIG_CGROUP_PIDS CONFIG_DEVTMPFS
run_variant ns CONFIG_USER_NS CONFIG_PID_NS CONFIG_IPC_NS
run_variant nft CONFIG_NETFILTER_XT_MATCH_ADDRTYPE CONFIG_NETFILTER_XT_TARGET_LOG CONFIG_NETFILTER_XT_MATCH_RECENT CONFIG_IP_SET CONFIG_IP_SET_HASH_IP CONFIG_IP_SET_HASH_NET CONFIG_NETFILTER_XT_SET
run_variant sysv CONFIG_SYSVIPC CONFIG_POSIX_MQUEUE
cp original.defconfig common/arch/arm64/configs/gki_defconfig
echo "Results: $result"
if grep -q "^CRC check failed" "$result"; then exit 1; fi
