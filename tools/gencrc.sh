#!/usr/bin/env bash
# Read an existing Kbuild command from a trusted local build.
# gencrc.sh TAG TRANSLATION_UNIT [REPLACEMENT_TREE] [OUT_COMMON]
set -eo pipefail
[[ $# -ge 2 && $# -le 4 && $1 =~ ^[a-zA-Z0-9_-]+$ && $2 =~ ^[a-zA-Z0-9_/-]+$ && $2 != /* ]] ||
  { echo "Usage: $0 TAG kernel/module [REPLACEMENT_TREE] [OUT_COMMON]" >&2; exit 2; }
OUT=$(realpath -e "${4:-${OUT_DIR:-out}/common}")
TMP=$(realpath -m "${GENCRC_DIR:-$OUT/../gencrc}")
mkdir -p "$TMP"
tag=$1
tu=$2
tree=
if [[ -n ${3:-} ]]; then tree=$(realpath -e "$3"); fi
cd "$OUT"
base=$(basename "$tu")
dir=$(dirname "$tu")
cmdfile="$dir/.$base.o.cmd"

if [ ! -f "$cmdfile" ]; then
    echo "NO_CMD $cmdfile" >&2
    exit 2
fi

cmd=$(head -1 "$cmdfile" | sed 's/^[^:]*:= //')

CLANG=${CLANG:-$OUT/../../prebuilts-master/clang/host/linux-x86/clang-r416183b/bin/clang}
if [ ! -x "$CLANG" ]; then
    CLANG=$(command -v clang) || { echo "NO_CLANG" >&2; exit 2; }
fi
cmd="${cmd/#clang /$CLANG }"

# Refuse unknown command formats so the original object cannot be overwritten.
needle="-c -o $tu.o "
[[ $cmd == *"$needle"* ]] || { echo "Unsupported Kbuild command" >&2; exit 2; }
cmd=${cmd/"$needle"/-E -D__GENKSYMS__ }
if [[ -n "$tree" ]]; then
    source_dir=$(realpath -e source)
    cmd=${cmd//"$source_dir"/"$tree"}
fi

eval "$cmd" > "$TMP/$tag.i" 2> "$TMP/$tag.cpp.err" || {
    echo "CPP_FAIL $tag" >&2
    tail -5 "$TMP/$tag.cpp.err" >&2
    exit 3
}

./scripts/genksyms/genksyms -r /dev/null -T "$TMP/$tag.types" \
    < "$TMP/$tag.i" > "$TMP/$tag.crc" 2> "$TMP/$tag.gk.err" || {
    echo "GENK_FAIL $tag" >&2
    tail -5 "$TMP/$tag.gk.err" >&2
    exit 4
}

echo "== $tag =="
grep -E "^__crc_(module_layout|cgroup_taskset_next|kmalloc_caches|_dev_err|_dev_info) " "$TMP/$tag.crc" || true
echo "-- 导出符号总数: $(grep -c '^__crc_' "$TMP/$tag.crc") --"
