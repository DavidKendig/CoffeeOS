# CoffeeOS build configuration, read by build/build.sh and packages/build.sh.

VERSION="$(head -1 "$TOP/VERSION")"
WORK="${WORK:-/work}"                 # on the build distro's own disk, never /mnt/c
ARCH=x86_64

# Void Linux's package repository (glibc).
VOID_REPO="${VOID_REPO:-https://repo-default.voidlinux.org/current}"
# Void's long-term kernel series. The kernel is Void's own package, so an installed system
# gets its security updates with: sudo xbps-install -Su
KERNEL=linux6.18

# Where CoffeeOS looks for updates when it starts: its own GitHub releases.
GITHUB_REPO="DavidKendig/CoffeeOS"
RELEASE_TAG="packages"
UPDATE_REPO="https://github.com/$GITHUB_REPO/releases/download/$RELEASE_TAG"

# Signs the packages. It lives outside the repository: whoever has it can update every CoffeeOS.
SIGNED_BY="CoffeeOS"
SIGNING_KEY="${SIGNING_KEY:-/root/.coffeeos/signing-key.pem}"

# Claude Code goes on the ISOs you make for yourself. It isn't CoffeeOS's to give away, so the ISO
# for GitHub (build.ps1 -Public) leaves it out; there, `claude` fetches it from Anthropic instead.
PUBLIC="${PUBLIC:-no}"
CLAUDE_REPO="https://downloads.claude.ai/claude-code-releases"
# The account of the live session.
LIVE_USER=java LIVE_NAME=Java
LIVE_PASSWORD=coffee
ISO_LABEL=COFFEEOS
