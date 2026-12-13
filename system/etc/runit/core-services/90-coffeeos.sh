# CoffeeOS: runs once at boot, before any service starts.
mkdir -p /run/coffeeos /run/user
# Booted from the CD: the desktop offers to install, and nothing is kept.
grep -qw rd.live.image /proc/cmdline && touch /run/coffeeos/live
# Compressed swap in memory, half the size of RAM: small machines go much further with it.
if modprobe -q zram 2>/dev/null && [ -e /sys/block/zram0/disksize ]; then
    echo zstd >/sys/block/zram0/comp_algorithm 2>/dev/null
    awk '/^MemTotal/ {printf "%d", $2 * 512}' /proc/meminfo >/sys/block/zram0/disksize 2>/dev/null &&
        mkswap /dev/zram0 >/dev/null 2>&1 && swapon -p 100 /dev/zram0
fi
