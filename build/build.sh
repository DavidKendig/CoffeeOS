#!/bin/bash
# Builds the CoffeeOS live ISO. Runs as root in the build distro (build.ps1 starts it there), or
# on any Void Linux x86_64 machine.
#
#   build/build.sh [STAGE...]
#
#   packages   CoffeeOS's own packages, signed, into $WORK/repo (packages/build.sh)
#   rootfs     the system tree: Void's packages from build/packages.txt, then CoffeeOS's
#   configure  users, services, languages smoke test, trimming
#   iso        the live initramfs, the squashfs and the hybrid BIOS + UEFI ISO
set -Eeuo pipefail
TOP="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$TOP/build/config.sh"
ROOT="$WORK/rootfs" CACHE="$WORK/cache" OUT="$WORK/out"
mkdir -p "$CACHE/xbps" "$OUT"
log() { printf '\e[1;34m==> %s\e[0m\n' "$*"; }
die() { printf '\e[1;31mERROR:\e[0m %s\n' "$*" >&2; exit 1; }
trap 'die "line $LINENO: $BASH_COMMAND"' ERR

attach() {
    local d
    for d in dev proc sys; do
        mkdir -p "$ROOT/$d"
        mountpoint -q "$ROOT/$d" || { mount --rbind "/$d" "$ROOT/$d"; mount --make-rslave "$ROOT/$d"; }
    done
    cp -L /etc/resolv.conf "$ROOT/etc/resolv.conf" 2>/dev/null || true
}
detach() {
    local d
    for d in sys proc dev; do if mountpoint -q "$ROOT/$d"; then umount -R "$ROOT/$d"; fi; done
}
in_root() { chroot "$ROOT" /usr/bin/env -i HOME=/root PATH=/usr/bin:/usr/sbin LANG=C.UTF-8 "$@"; }
# xbps waits for ever on a connection that has gone quiet. So downloads come first, on their own,
# and are started again when they take too long; what has arrived by then is kept.
xbps() {
    local try
    for try in 1 2 3 4 5 6; do
        if XBPS_ARCH=$ARCH timeout -k 5 300 xbps-install -y -D -r "$ROOT" -c "$CACHE/xbps" "$@" >>"$WORK/xbps.log" 2>&1; then break; fi
        [ "$try" -lt 6 ] || { tail -30 "$WORK/xbps.log"; die "the packages could not be downloaded; see $WORK/xbps.log"; }
        echo "    the download stopped; trying again"
        sleep 5
    done
    XBPS_ARCH=$ARCH xbps-install -y -r "$ROOT" -c "$CACHE/xbps" "${@/#-S/-y}" >>"$WORK/xbps.log" 2>&1 || { tail -30 "$WORK/xbps.log"; die "xbps-install failed; see $WORK/xbps.log"; }
}

stage_packages() { bash "$TOP/packages/build.sh"; }
stage_index() { bash "$TOP/packages/build.sh" --index; } # for release.ps1

stage_rootfs() {
    log "System tree from Void Linux"
    detach
    # --one-file-system: should something still be mounted in there, it is left alone.
    rm -rf --one-file-system "${WORK:?}/rootfs"
    mkdir -p "$ROOT/var/db/xbps/keys" "$ROOT/etc/xbps.d" "$ROOT/etc"
    cp /var/db/xbps/keys/*.plist "$ROOT/var/db/xbps/keys/"
    local key # file names spell the fingerprint with "-", because Windows doesn't allow ":"
    for key in "$TOP"/packages/keys/*.plist; do cp "$key" "$ROOT/var/db/xbps/keys/$(basename "$key" | tr - :)"; done
    # Manuals for other languages and developers' documentation stay out, now and after updates.
    printf 'noextract=%s\n' '/usr/share/locale/*' '!/usr/share/locale/en*' '!/usr/share/locale/locale.alias' '/usr/share/doc/*' '/usr/share/gtk-doc/*' \
        '/usr/share/man/??/*' '/usr/share/man/??_*/*' >"$ROOT/etc/xbps.d/10-coffeeos-trim.conf"
    : >"$WORK/xbps.log"
    local list
    mapfile -t list < <(sed 's/#.*//' "$TOP/build/packages.txt" | tr -s ' \t' '\n' | sed '/^$/d')
    attach
    echo "    ${#list[@]} packages and what they need"
    xbps -S -R "$VOID_REPO" "${list[@]}"
    log "CoffeeOS's packages"
    xbps -S -R "$WORK/repo" -R "$VOID_REPO" coffeeos-system pdfcraft wordcraft deckcraft gridcraft rustdesk brave-browser codex
    detach
    echo "    $(xbps-query -r "$ROOT" -l | wc -l) packages, $(du -sh "$ROOT" | cut -f1)"
}

stage_configure() {
    log "Configuring"
    attach
    # While working on CoffeeOS itself: bring its packages up to date without a new tree.
    xbps -f -R "$WORK/repo" -R "$VOID_REPO" coffeeos-desktop coffeeos-system
    claude_code
    echo coffeeos-live >"$ROOT/etc/hostname"
    printf '127.0.0.1\tlocalhost\n::1\t\tlocalhost\n127.0.1.1\tcoffeeos-live\n' >"$ROOT/etc/hosts"
    echo 'LANG=en_US.UTF-8' >"$ROOT/etc/locale.conf"
    sed -i 's/^#en_US.UTF-8 UTF-8/en_US.UTF-8 UTF-8/' "$ROOT/etc/default/libc-locales"
    in_root xbps-reconfigure -f glibc-locales >/dev/null 2>&1
    ln -sfn /usr/share/zoneinfo/UTC "$ROOT/etc/localtime"

    in_root id "$LIVE_USER" >/dev/null 2>&1 || in_root useradd -m -c "$LIVE_NAME" -s /bin/bash -G wheel,audio,video,input,users "$LIVE_USER"
    # -c writes the hash itself: Void's PAM rules for chpasswd accept a change without making it.
    echo "$LIVE_USER:$LIVE_PASSWORD" | in_root chpasswd -c SHA512
    grep -q "^$LIVE_USER:\\\$6\\\$" "$ROOT/etc/shadow" || die "the live user has no password"
    in_root passwd -l root >/dev/null
    # Only in the live session, whose password is printed in the README; the installer removes it.
    echo "$LIVE_USER ALL=(ALL) NOPASSWD: ALL" >"$ROOT/etc/sudoers.d/live"
    chmod 440 "$ROOT/etc/sudoers.d/live"
    in_root visudo -cq || die "the sudo rules are invalid"

    local s enabled="$ROOT/etc/runit/runsvdir/default"
    find "$enabled" -maxdepth 1 -type l -delete
    for s in udevd acpid dhcpcd agetty-tty1 agetty-tty2 agetty-tty3 coffeeos-update coffeeos-desktop coffeeos-vbox; do
        [ -d "$ROOT/etc/sv/$s" ] || die "there is no service called $s"
        ln -s "/etc/sv/$s" "$enabled/$s"
    done
    # An SSH server with the live session's well-known password would be an open door: off.
    in_root fc-cache -f >/dev/null 2>&1 || true
    in_root update-desktop-database -q /usr/share/applications 2>/dev/null || true
    in_root update-mime-database /usr/share/mime >/dev/null 2>&1 || true

    log "Trimming"
    # A lone .rmeta, without its .rlib, only serves compiler plug-ins; cargo and rustc don't use it.
    local m
    for m in "$ROOT"/usr/lib/rustlib/*/lib/*.rmeta; do if [ -e "$m" ] && [ ! -e "${m%.rmeta}.rlib" ]; then rm -f "$m"; fi; done
    find "$ROOT/boot" -name 'initramfs-*' -delete
    find "$ROOT/var/log" -type f -delete
    rm -f "$ROOT/etc/resolv.conf" "$ROOT/etc/machine-id"
    find "$ROOT/etc/ssh" -name 'ssh_host_*' -delete

    log "Compiling a program in each language"
    local t="$ROOT/tmp/smoke"
    mkdir -p "$t"
    cp "$TOP"/build/smoke/* "$t/"
    in_root bash -lc 'cd /tmp/smoke && g++ -O2 hello.cpp -o cpp && ./cpp && rustc -O hello.rs -o rs && ./rs && python3 hello.py && javac Hello.java && java Hello' | sed 's/^/    /'
    [ "${PIPESTATUS[0]}" = 0 ] || die "a language doesn't work"
    find "$ROOT/tmp" -mindepth 1 -delete
    detach
    missing_libraries
    echo "    $(du -sh "$ROOT" | cut -f1)"
}

# Anthropic's assistant for the terminal, checked against the checksum published beside it.
claude_code() {
    local version file sum
    rm -rf "${ROOT:?}/opt/claude-code"
    if [ "$PUBLIC" = yes ]; then echo "    without Claude Code: this ISO is for everyone"; return 0; fi
    version=$(curl -fsSL --retry 3 "$CLAUDE_REPO/latest")
    file="$CACHE/claude-$version"
    if [ ! -s "$file" ]; then
        echo "    downloading Claude Code $version"
        curl -fsSL --retry 4 -o "$file.part" "$CLAUDE_REPO/$version/linux-x64/claude"
        mv "$file.part" "$file"
    fi
    sum=$(curl -fsSL --retry 3 "$CLAUDE_REPO/$version/manifest.json" | jq -r '.platforms["linux-x64"].checksum')
    [ "$(sha256sum "$file" | cut -d' ' -f1)" = "$sum" ] || die "$file: the checksum does not match; delete it and try again"
    install -Dm755 "$file" "$ROOT/opt/claude-code/claude"
    echo "    Claude Code $version"
}

# Every library that CoffeeOS's own packages link must be in the image.
missing_libraries() {
    local missing
    missing=$(for f in "$ROOT"/usr/bin/coffeeos "$ROOT"/opt/craft/*/bin/* "$ROOT"/usr/share/rustdesk/rustdesk "$ROOT"/usr/share/rustdesk/lib/*.so "$ROOT"/opt/brave.com/brave/brave; do
        readelf -d "$f" 2>/dev/null | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p'
    done | sort -u | while read -r lib; do
        [ -e "$ROOT/usr/lib/$lib" ] || [ -e "$ROOT/usr/share/rustdesk/lib/$lib" ] || [ -L "$ROOT/usr/share/rustdesk/lib/$lib" ] || [ -n "$(find "$ROOT/opt/craft" -name "$lib" -print -quit)" ] || echo "$lib"
    done)
    [ -z "$missing" ] || die "the image lacks these libraries: $(echo $missing)"
}

stage_iso() {
    log "Live initramfs"
    local tree="$WORK/iso" kernel sfs name="CoffeeOS-$VERSION-x86_64.iso"
    kernel=$(ls "$ROOT/usr/lib/modules" | sort -V | tail -1)
    mkdir -p "$tree/boot/grub" "$tree/LiveOS"
    attach
    in_root dracut --quiet --force --no-hostonly --no-hostonly-cmdline --add dmsquash-live --omit "plymouth network nfs lvm mdraid crypt btrfs" \
        --add-drivers "sr_mod isofs squashfs overlay ahci ata_piix virtio_blk virtio_scsi virtio_pci usb_storage uas nvme" --zstd /tmp/live.img "$kernel"
    mv "$ROOT/tmp/live.img" "$tree/boot/initrd.img"
    detach
    cp "$ROOT/boot/vmlinuz-$kernel" "$tree/boot/vmlinuz"
    cp "$ROOT/usr/share/coffeeos/boot.png" "$tree/boot/grub/"
    sed -e "s/@VERSION@/$VERSION/g" -e "s/@LABEL@/$ISO_LABEL/g" "$TOP/build/iso/grub.cfg" >"$tree/boot/grub/grub.cfg"
    echo "    Linux $kernel, initramfs $(du -h "$tree/boot/initrd.img" | cut -f1)"

    log "Squashing the system"
    sfs="$tree/LiveOS/squashfs.img"
    rm -f "${sfs:?}"
    mksquashfs "$ROOT" "$sfs" -noappend -quiet -no-progress -b 1M -comp zstd -Xcompression-level "${ZSTD_LEVEL:-19}" -wildcards -e 'proc/*' 'sys/*' 'dev/*' 'run/*' 'tmp/*'
    echo "    $(du -h "$sfs" | cut -f1)"

    log "ISO"
    rm -f "${OUT:?}/${name:?}"
    grub-mkrescue -o "$OUT/$name" "$tree" --compress=xz -volid "$ISO_LABEL" >"$WORK/iso.log" 2>&1 || { tail -20 "$WORK/iso.log"; die "grub-mkrescue failed"; }
    (cd "$OUT" && sha256sum "$name" >"$name.sha256")
    local to=out
    if [ "$PUBLIC" = yes ]; then to=out/public; fi
    mkdir -p "$TOP/$to"
    cp "$OUT/$name" "$OUT/$name.sha256" "$TOP/$to/"
    echo "    $to/$name  ($(du -h "$OUT/$name" | cut -f1))"
}

stages=("$@")
[ $# -gt 0 ] || stages=(packages rootfs configure iso)
for s in "${stages[@]}"; do declare -F "stage_$s" >/dev/null || die "there is no stage called $s"; done
start=$SECONDS
for s in "${stages[@]}"; do "stage_$s"; done
log "Done in $(((SECONDS - start) / 60)) min $(((SECONDS - start) % 60)) s"
