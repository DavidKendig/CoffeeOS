#!/bin/bash
# Builds CoffeeOS's own packages and collects them in a signed xbps repository ($WORK/repo):
#
#   coffeeos-desktop   the C++ desktop and its applications
#   coffeeos-system    services, the updater, the installer, settings
#   pdfcraft wordcraft deckcraft gridcraft   the ArtCraft tools, from their GitHub releases
#   rustdesk           remote desktop, from its official .deb
#   brave-browser      web browser, from its official .deb
#   codex              ChatGPT for the terminal, from OpenAI's GitHub releases
#
#   packages/build.sh [-f] [PACKAGE...]   builds those, or all of them; -f rebuilds finished ones
#   packages/build.sh --keygen            makes the signing key, once
#
# Runs as root in the build distro. Publishing is release.ps1's job.
set -Eeuo pipefail
TOP="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$TOP/build/config.sh"
REPO="$WORK/repo" CACHE="$WORK/cache" STAGE="$WORK/stage"
mkdir -p "$REPO" "$CACHE" "$STAGE"
log() { printf '\e[1m==> %s\e[0m\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
trap 'die "line $LINENO: $BASH_COMMAND"' ERR

fetch() { # URL FILE
    [ -s "$2" ] && return 0
    echo "    downloading $(basename "$2")"
    curl -fsSL --retry 4 --retry-delay 2 -o "$2.part" "$1"
    mv "$2.part" "$2"
}

# Makes an empty staging folder and prints its path.
stage() {
    local dir="${STAGE:?}/${1:?}"
    rm -rf "${STAGE:?}/${1:?}"
    mkdir -p "$dir"
    echo "$dir"
}

# The Void package that provides a shared library. (apulse stands in for PulseAudio, but only for
# programs started through its wrapper.)
provider() { xbps-query -R -p shlib-provides -s "$1" | awk -F': ' -v lib="$1" '$1 !~ /^apulse-/ && index(" " $2 " ", lib) { print $1; exit }'; }

# The packages whose libraries the programs under $1 load, leaving out those it brings itself.
library_depends() {
    local root=$1 lib pkg
    find "$root" -type f \( -perm -u+x -o -name '*.so*' \) -print0 | xargs -0 -r -n1 sh -c 'readelf -d "$0" 2>/dev/null || true' |
        sed -n 's/.*Shared library: \[\(.*\)\]/\1/p' | sort -u | while read -r lib; do
        [ -n "$(find "$root" -name "$lib" -print -quit)" ] && continue
        case "$lib" in ld-linux*) continue ;; esac
        pkg=$(provider "$lib")
        if [ -z "$pkg" ]; then echo "    no Void package provides $lib" >&2; continue; fi
        echo "$(xbps-uhelper getpkgname "$pkg")>=0"
    done | sort -u | tr '\n' ' '
}

pack() { # NAME VERSION_REVISION DESCRIPTION LICENSE HOMEPAGE ROOT DEPENDS [xbps-create options]
    local name=$1 version=$2 description=$3 license=$4 home=$5 root=$6 depends=$7 old
    shift 7
    # Files come from NTFS, where everything looks executable and owned by whoever asks.
    chown -R 0:0 "$root"
    for old in "${REPO:?}/${name:?}"-[0-9]*."${ARCH:?}".xbps; do rm -f "${old:?}" "${old:?}.sig2"; done
    (cd "$REPO" && xbps-create -q -A "$ARCH" -n "$name-$version" -s "$description" -l "$license" -H "$home" -D "$depends" "$@" "$root")
    echo "    $name-$version  ($(du -h "$REPO/$name-$version.$ARCH.xbps" | cut -f1))"
}
have() { [ "$force" = no ] && [ -f "$REPO/$1-$2.$ARCH.xbps" ] && echo "    $1-$2 is already built"; }

# ---- CoffeeOS itself ------------------------------------------------------------------------
build_desktop() {
    log "coffeeos-desktop $VERSION"
    local b="$WORK/build-desktop" root size
    cmake -S "$TOP/desktop" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr >"$WORK/cmake.log" 2>&1 ||
        { tail -20 "$WORK/cmake.log"; die "configuring failed"; }
    ninja -C "$b" >"$WORK/ninja.log" 2>&1 || { grep -E 'error|FAILED' "$WORK/ninja.log" | head -20; die "compiling failed"; }
    (cd "$b" && ctest --output-on-failure >"$WORK/ctest.log" 2>&1) || { tail -30 "$WORK/ctest.log"; die "the checks failed"; }
    echo "    $(grep -E 'tests passed' "$WORK/ctest.log")"
    root=$(stage desktop)
    install -Dsm755 "$b/coffeeos" "$root/usr/bin/coffeeos"
    ln -s coffeeos "$root/usr/bin/zenity" # how the Craft tools ask for file dialogs
    install -Dm644 "$TOP/LICENSE" "$root/usr/share/licenses/coffeeos-desktop/LICENSE"
    for size in 48 128; do
        mkdir -p "$root/usr/share/icons/hicolor/${size}x$size/apps"
        "$b/coffeeos" draw logo "$root/usr/share/icons/hicolor/${size}x$size/apps/coffeeos.png" "$size"
    done
    install -Dm644 -t "$root/usr/share/coffeeos/wallpaper" "$TOP"/desktop/wallpaper/*.png
    "$b/coffeeos" draw boot "$root/usr/share/coffeeos/boot.png" 1024x768
    pack coffeeos-desktop "${VERSION}_1" "CoffeeOS's desktop: window manager, office, media and system tools" "Apache-2.0" \
        "https://github.com/$GITHUB_REPO" "$root" "$(library_depends "$root") liberation-fonts-ttf>=0 dejavu-fonts-ttf>=0 librsvg>=0 xdg-utils>=0" \
        --provides "zenity-4.0_1" --conflicts "zenity<4.0_1"
}

build_system() {
    log "coffeeos-system $VERSION"
    local root f
    root=$(stage system)
    rsync -rl --chmod=D755,F644 "$TOP/system/" "$root/"
    chmod 755 "$root"/usr/bin/* "$root"/usr/libexec/coffeeos/* "$root"/etc/sv/*/run "$root/etc/sv/coffeeos-desktop/finish"
    chmod 750 "$root/etc/sudoers.d"
    chmod 440 "$root/etc/sudoers.d/coffeeos"
    # runit keeps its state on /run, so services work from a read-only or copied system.
    for f in "$root"/etc/sv/*; do ln -s "/run/runit/supervise.$(basename "$f")" "$f/supervise"; done
    sed -i "s/@VERSION@/$VERSION/g" "$root/usr/share/coffeeos/os-release"
    echo "repository=$UPDATE_REPO" >"$root/usr/share/xbps.d/90-coffeeos.conf"
    mkdir -p "$root/var/db/xbps/keys"
    for f in "$TOP"/packages/keys/*.plist; do
        if [ -e "$f" ]; then install -m644 "$f" "$root/var/db/xbps/keys/$(basename "$f" | tr - :)"; fi
    done
    # Files that belong to Void's base packages are set when this one is installed or updated.
    cat >"$root/INSTALL" <<'SCRIPT'
#!/bin/sh
ACTION="$1"
if [ "$ACTION" = post ]; then
    cp -f usr/share/coffeeos/os-release usr/lib/os-release
    cp -f usr/share/coffeeos/motd etc/motd
    printf 'CoffeeOS \\r (\\l)\n\n' >etc/issue
fi
exit 0
SCRIPT
    chmod 755 "$root/INSTALL"
    pack coffeeos-system "${VERSION}_1" "CoffeeOS's services, updater, installer and settings" "Apache-2.0" \
        "https://github.com/$GITHUB_REPO" "$root" \
        "coffeeos-desktop>=${VERSION}_1 bash>=0 curl>=0 sudo>=0 xbps>=0 util-linux>=0 xorg-server>=0 xinit>=0 xauth>=0 xrandr>=0 xset>=0 libxcvt>=0 xf86-input-libinput>=0" \
        --config-files "/etc/coffeeos/desktop.conf /etc/coffeeos/update.conf"
}

# ---- the ArtCraft tools ------------------------------------------------------------------------
latest() { curl -fsSL --retry 3 "https://api.github.com/repos/$1/releases/latest"; }
CRAFT_REVISION=3

build_craft() { # NAME "Menu name" DESCRIPTION EXTENSIONS
    local name=$1 title=$2 description=$3 extensions=$4 json tag version url file sums root app entry f
    log "$name"
    json=$(latest "storytold/$name")
    tag=$(jq -r .tag_name <<<"$json")
    version=${tag#v}
    have "$name" "${version}_$CRAFT_REVISION" && return 0
    url=$(jq -r '[.assets[] | select(.name | test("-linux-x86_64\\.tar\\.gz$")) |
                  select(.name | test("-(cli|server)-") | not)][0].browser_download_url // empty' <<<"$json")
    [ -n "$url" ] || die "$name has no Linux download in $tag"
    file="$CACHE/$(basename "$url")" sums="$CACHE/$name-$version.sums"
    fetch "$url" "$file"
    fetch "$(dirname "$url")/SHA256SUMS.txt" "$sums"
    [ "$(sha256sum "$file" | cut -d' ' -f1)" = "$(sed 's/ \*/  /' "$sums" | awk -v f="$(basename "$file")" '$2 == f {print $1}')" ] ||
        die "$(basename "$file"): the checksum does not match; delete $file and try again"
    root=$(stage "$name")
    app="$root/opt/craft/$name"
    mkdir -p "$app" "$root/usr/bin" "$root/usr/share/applications" "$root/usr/share/licenses/$name"
    tar -C "$app" --strip-components=1 --no-same-owner -xzf "$file"
    for f in "$app"/bin/*; do ln -s "/opt/craft/$name/bin/$(basename "$f")" "$root/usr/bin/"; done
    if [ "$name" = gridcraft ]; then ln -s gridcraft "$root/usr/bin/sheetcraft"; fi
    for f in icons mime; do if [ -d "$app/share/$f" ]; then cp -a "$app/share/$f" "$root/usr/share/"; fi; done
    entry=$(find "$app/share/applications" -name '*.desktop' | head -1)
    [ -n "$entry" ] || die "$name brings no .desktop file"
    sed -E -e '/^(Name|Comment|GenericName)\[/d' -e "s|^Name=.*|Name=$title|" -e "s|^Comment=.*|Comment=$description|" \
        -e 's|^Categories=.*|Categories=Office;|' -e "s|^\[Desktop Entry\]|&\nX-CoffeeOS-Extensions=$extensions|" \
        "$entry" >"$root/usr/share/applications/$name.desktop"
    find "$app" \( -iname 'LICENSE*' -o -iname 'NOTICE*' \) -type f -exec cp {} "$root/usr/share/licenses/$name/" \;
    # The last group is loaded at run time, so the library check can't see it: windows, keys, graphics.
    pack "$name" "${version}_$CRAFT_REVISION" "$description" "Apache-2.0 OR MIT" "https://github.com/storytold/$name" "$root" \
        "$(library_depends "$root") vulkan-loader>=0 mesa-vulkan-lavapipe>=0 mesa-dri>=0 libglvnd>=0 libxkbcommon-x11>=0 libX11>=0 libXcursor>=0 libXi>=0 libXrandr>=0 xdg-utils>=0"
}

# Downloads a release's file, checked against the checksum GitHub has for it, and prints its path.
release_file() { # RELEASE_JSON NAME_PATTERN
    local asset url digest file
    asset=$(jq --arg p "$2" '[.assets[] | select(.name | test($p))][0]' <<<"$1")
    url=$(jq -r '.browser_download_url // empty' <<<"$asset")
    digest=$(jq -r '.digest // empty' <<<"$asset")
    [ -n "$url" ] || die "the release has no file like $2"
    # Some projects give their files the same name in every release.
    file="$CACHE/$(jq -r .tag_name <<<"$1" | tr / -)-$(basename "$url")"
    fetch "$url" "$file" >&2
    [ -z "$digest" ] || [ "sha256:$(sha256sum "$file" | cut -d' ' -f1)" = "$digest" ] ||
        die "$(basename "$file"): the checksum does not match; delete $file and try again"
    echo "$file"
}

# ---- Brave ------------------------------------------------------------------------------------------
build_brave() {
    log "brave-browser"
    local json version file deb root app size
    json=$(latest brave/brave-browser)
    version=$(jq -r .tag_name <<<"$json")
    version=${version#v}
    have brave-browser "${version}_1" && return 0
    file=$(release_file "$json" '^brave-browser_[0-9.]+_amd64\.deb$')
    deb=$(stage brave-deb)
    (cd "$deb" && ar x "$file")
    tar -C "$deb" --no-same-owner -xf "$deb"/data.tar.*
    root=$(stage brave)
    app="$root/opt/brave.com/brave"
    mkdir -p "$root/opt" "$root/usr/bin" "$root/usr/share/applications"
    mv "$deb/opt/brave.com" "$root/opt/"
    # Debian's own business: its updates and security profiles.
    rm -rf "${app:?}/cron" "${app:?}/apparmor.d"
    ln -s /opt/brave.com/brave/brave-browser "$root/usr/bin/brave-browser"
    ln -s brave-browser "$root/usr/bin/brave"
    # Windows get CoffeeOS's frame instead of one that Brave draws.
    echo '{"browser":{"custom_chrome_frame":false}}' >"$app/initial_preferences"
    sed -E -e '/^(Name|Comment|GenericName)\[/d' -e 's|^Name=Brave.*|Name=Brave|' -e 's|^Comment=.*|Comment=Web browser|' \
        -e 's|brave-browser-stable|brave-browser|' -e 's|^\[Desktop Entry\]|&\nX-CoffeeOS-Extensions=html;htm;xhtml;url;|' \
        "$deb/usr/share/applications/brave-browser.desktop" >"$root/usr/share/applications/brave-browser.desktop"
    for size in 48 128; do
        install -Dm644 "$app/product_logo_$size.png" "$root/usr/share/icons/hicolor/${size}x$size/apps/brave-browser.png"
    done
    install -Dm644 "$app/LICENSE" "$root/usr/share/licenses/brave-browser/LICENSE"
    pack brave-browser "${version}_1" "Web browser" "MPL-2.0" "https://brave.com" "$root" \
        "$(library_depends "$root") gtk+3>=0 liberation-fonts-ttf>=0 ca-certificates>=0 xdg-utils>=0"
}

# ---- Codex ------------------------------------------------------------------------------------------
build_codex() {
    log "codex"
    local json tag version file root f
    json=$(latest openai/codex)
    tag=$(jq -r .tag_name <<<"$json")
    version=${tag#rust-v}
    have codex "${version}_1" && return 0
    file=$(release_file "$json" '^codex-package-x86_64-unknown-linux-musl\.tar\.zst$')
    root=$(stage codex)
    mkdir -p "$root/opt/codex" "$root/usr/bin" "$root/usr/share/applications"
    # Talking to it needs a microphone, and 40 MB more.
    tar -C "$root/opt/codex" --no-same-owner --zstd --exclude='*/voice' -xf "$file"
    ln -s /opt/codex/bin/codex "$root/usr/bin/codex"
    ln -s codex "$root/usr/bin/chatgpt"
    cat >"$root/usr/share/applications/codex.desktop" <<'ENTRY'
[Desktop Entry]
Type=Application
Name=ChatGPT
Comment=Codex, OpenAI's assistant for the terminal
Exec=codex
Terminal=true
Categories=Office;
ENTRY
    for f in LICENSE NOTICE; do
        fetch "https://raw.githubusercontent.com/openai/codex/$tag/$f" "$CACHE/codex-$version-$f"
        install -Dm644 "$CACHE/codex-$version-$f" "$root/usr/share/licenses/codex/$f"
    done
    pack codex "${version}_1" "ChatGPT for the terminal" "Apache-2.0" "https://github.com/openai/codex" "$root" "git>=0 ca-certificates>=0 xdg-utils>=0"
}

# ---- RustDesk ---------------------------------------------------------------------------------------
build_rustdesk() {
    log "rustdesk"
    local json version file root deb
    json=$(latest rustdesk/rustdesk)
    version=$(jq -r .tag_name <<<"$json")
    have rustdesk "${version}_3" && return 0
    file=$(release_file "$json" '^rustdesk-[0-9.]+-x86_64\.deb$')
    deb=$(stage rustdesk-deb)
    (cd "$deb" && ar x "$file")
    tar -C "$deb" --no-same-owner -xf "$deb"/data.tar.*
    root=$(stage rustdesk)
    cp -a "$deb/usr" "$root/usr"
    rm -rf "${root:?}/usr/lib/systemd" "${root:?}/usr/share/rustdesk/files"
    mkdir -p "$root/usr/bin"
    ln -sf /usr/share/rustdesk/rustdesk "$root/usr/bin/rustdesk"
    # Debian's libxdo is .so.3; Void's .so.4 has the same functions.
    [ -e "$root/usr/share/rustdesk/lib/libxdo.so.3" ] || ln -s /usr/lib/libxdo.so.4 "$root/usr/share/rustdesk/lib/libxdo.so.3"
    find "$root/usr/share/applications" -name '*link*.desktop' -delete
    sed -i -e 's/^Categories=.*/Categories=Office;/' -e 's/^Comment=.*/Comment=Control other computers, or let them control this one/' \
        "$root/usr/share/applications/rustdesk.desktop"
    # The .deb leaves the licence out, and the AGPL asks for it to come along.
    fetch "https://raw.githubusercontent.com/rustdesk/rustdesk/$version/LICENCE" "$CACHE/rustdesk-$version-LICENCE"
    install -Dm644 "$CACHE/rustdesk-$version-LICENCE" "$root/usr/share/licenses/rustdesk/LICENCE"
    pack rustdesk "${version}_3" "Remote desktop software" "AGPL-3.0-only" "https://rustdesk.com" "$root" \
        "$(library_depends "$root") xdotool>=0 gtk+3>=0 xdg-utils>=0"
}

# ---- signing --------------------------------------------------------------------------------------------
keygen() {
    if [ -f "$SIGNING_KEY" ]; then
        echo "The signing key is already at $SIGNING_KEY"
    else
        mkdir -p "$(dirname "$SIGNING_KEY")"
        (umask 077; openssl genrsa -traditional -out "$SIGNING_KEY" 4096 2>/dev/null)
        log "Made the signing key $SIGNING_KEY"
    fi
    # The public half, the way xbps stores trusted keys: let a scratch system import it.
    local t f server
    t=$(stage keygen)
    mkdir -p "$t/pkg" "$t/repo" "$t/root"
    (cd "$t/repo" && xbps-create -q -A noarch -n key-1_1 -s key "$t/pkg")
    xbps-rindex -a "$t"/repo/*.xbps >/dev/null
    xbps-rindex -s --signedby "$SIGNED_BY" --privkey "$SIGNING_KEY" "$t/repo" >/dev/null
    python3 -I -m http.server 8899 --bind 127.0.0.1 --directory "$t/repo" >/dev/null 2>&1 &
    server=$!
    sleep 1
    echo y | XBPS_ARCH=$ARCH xbps-install -r "$t/root" -i -R http://127.0.0.1:8899 -S >/dev/null 2>&1 || true
    kill "$server"
    for f in "$t"/root/var/db/xbps/keys/*.plist; do
        [ -e "$f" ] || die "xbps did not import the key"
        cp "$f" "$TOP/packages/keys/$(basename "$f" | tr : -)"
    done
    ls "$TOP/packages/keys"
}

index() {
    log "Indexing and signing"
    local f
    [ -f "$SIGNING_KEY" ] || die "there is no signing key yet; run: packages/build.sh --keygen"
    rm -f "${REPO:?}/${ARCH:?}-repodata"
    xbps-rindex -f -a "$REPO"/*.xbps >/dev/null
    xbps-rindex -s --signedby "$SIGNED_BY" --privkey "$SIGNING_KEY" "$REPO" >/dev/null
    for f in "$REPO"/*.xbps; do
        [ "$f.sig2" -nt "$f" ] || xbps-rindex -S --privkey "$SIGNING_KEY" "$f" >/dev/null
    done
    echo "    $(ls "$REPO"/*.xbps | wc -l) packages, $(du -sh "$REPO" | cut -f1), in $REPO"
}

force=no
[ "${1:-}" = -f ] && { force=yes; shift; }
case "${1:-}" in
--keygen) keygen; exit ;;
--index) index; exit ;;
esac
for p in "${@:-all}"; do
    [ "$p" = all ] && continue
    case "$p" in desktop | system | pdfcraft | wordcraft | deckcraft | gridcraft | rustdesk | brave | codex) ;; *) die "there is no package called $p" ;; esac
done
[ $# -gt 0 ] || set -- desktop system pdfcraft wordcraft deckcraft gridcraft rustdesk brave codex
for p in "$@"; do
    case "$p" in
    desktop | system | rustdesk | brave | codex) "build_$p" ;;
    pdfcraft) build_craft pdfcraft PdfCraft "Read and edit PDF files" "pdf;" ;;
    wordcraft) build_craft wordcraft WordCraft "Word processor" "docx;odt;rtf;txt;doc;docm;dotx;ott;" ;;
    deckcraft) build_craft deckcraft DeckCraft "Presentations and slide shows" "pptx;ppt;ppsx;odp;" ;;
    gridcraft) build_craft gridcraft GridCraft "Spreadsheet with formulas and charts" "xlsx;ods;csv;tsv;xls;xlsm;ots;" ;;
    esac
done
index
