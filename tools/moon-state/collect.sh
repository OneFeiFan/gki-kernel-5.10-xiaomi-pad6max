#!/system/bin/sh
# Read only. Pass a fixture root for a local, offline test.
root=$1
p=$root/proc
s=$root/sys

value() {
    if [ -r "$2" ] && line=$(cat "$2" 2>/dev/null) && [ -n "$line" ]; then
        printf '%s %s\n' "$1" "$line"
    else
        printf '%s ?\n' "$1"
    fi
}
rows() {
    if [ -r "$2" ] && data=$(cat "$2" 2>/dev/null) && [ -n "$data" ]; then
        printf '%s\n' "$data" | while IFS= read -r line; do
            printf '%s %s\n' "$1" "$line"
        done
    else
        printf '%s ?\n' "$1"
    fi
}

echo 'format 1'
value boot "$p/sys/kernel/random/boot_id"
value kernel "$p/sys/kernel/osrelease"
value start "$p/uptime"
rows reclaim "$p/yudi_async_reclaim"
rows slab "$p/yudi_async_slab"
rows iorap "$p/yudi_iorap"
rows policy "$p/yudi_page_policy"
rows look "$s/module/rmap/parameters/yudi_look_around_stats"
rows bio "$s/module/page_io/parameters/zram_bio_stats"
rows pressure "$p/pressure/memory"
if [ -r "$p/vmstat" ]; then
    grep -E '^(pswpin|pswpout|pgmajfault|workingset_refault_file|pgscan_kswapd|pgsteal_kswapd) ' "$p/vmstat"
fi
binder_seen=no
for stats in "$s/kernel/debug/binder/stats" "$root/dev/binderfs/binder_logs/stats" "$root/d/binder/stats"; do
    if [ -r "$stats" ] && grep '^yudi_sched ' "$stats" 2>/dev/null; then
        binder_seen=yes
        break
    fi
done
[ "$binder_seen" = yes ] || echo 'yudi_sched ?'
for d in "$s"/block/zram[0-9]*; do
    [ -d "$d" ] || continue
    dev=$(basename "$d")
    printf '%s\n' "$dev" | grep -Eq '^zram[0-9]+$' || continue
    if ! swaps=$(cat "$p/swaps" 2>/dev/null); then
        active='?'
    elif printf '%s\n' "$swaps" | grep -qE "/$dev[[:space:]]"; then
        active=yes
    else
        active=no
    fi
    printf '%s.active %s\n' "$dev" "$active"
    # Only expose whether there is a backing device, never its path.
    if back=$(cat "$d/backing_dev" 2>/dev/null) && [ -n "$back" ]; then
        [ "$back" = none ] && status=no || status=yes
    else
        status='?'
    fi
    printf '%s.backing %s\n' "$dev" "$status"
    for attr in disksize comp_algorithm writeback_limit_enable writeback_limit mm_stat io_stat bd_stat; do
        value "$dev.$attr" "$d/$attr"
    done
done
value end "$p/uptime"
