<#
.SYNOPSIS
  Creates the CoffeeOS build environment: a WSL2 distro running Void Linux (glibc).

.DESCRIPTION
  The whole OS build runs inside this distro, on its own ext4 disk under -BuildRoot.
  Nothing is installed on Windows itself. Remove it at any time with:
      wsl --unregister CoffeeOS-Build
#>
param(
    [string]$BuildRoot = "D:\CoffeeOS-Build",
    [string]$DistroName = "CoffeeOS-Build",
    [string]$VoidRootfs = "void-x86_64-ROOTFS-20250202.tar.xz",
    [string]$VoidSha256 = "3f48e6673ac5907a897d913c97eb96edbfb230162731b4016562c51b3b8f1876"
)
# Native tools write progress to stderr, which Windows PowerShell would turn into errors
# under "Stop": exit codes are checked explicitly instead.
$ErrorActionPreference = "Continue"

$existing = (wsl.exe -l -q) -replace "`0", "" | Where-Object { $_.Trim() -eq $DistroName }
if (-not $existing) {
    New-Item -ItemType Directory -Force -Path "$BuildRoot\wsl", "$BuildRoot\dl" | Out-Null
    $xz = Join-Path "$BuildRoot\dl" $VoidRootfs
    if (-not (Test-Path $xz)) {
        Write-Host "Downloading $VoidRootfs ..."
        curl.exe -sSfL --retry 3 -o $xz "https://repo-default.voidlinux.org/live/current/$VoidRootfs"
        if ($LASTEXITCODE -ne 0) { throw "download of $VoidRootfs failed" }
    }
    $sum = (Get-FileHash -Algorithm SHA256 $xz).Hash.ToLower()
    if ($sum -ne $VoidSha256) { throw "SHA256 mismatch for $VoidRootfs ($sum)" }

    # wsl --import wants a plain or gzip tarball, so unpack the .xz with Python's lzma.
    $tar = $xz -replace '\.xz$', ''
    if (-not (Test-Path $tar)) {
        $py = (Get-Command python -ErrorAction Stop).Source
        & $py -I -c "import lzma,shutil,sys; shutil.copyfileobj(lzma.open(sys.argv[1]), open(sys.argv[2],'wb'), 1<<20)" $xz $tar
        if ($LASTEXITCODE -ne 0) { throw "decompressing $VoidRootfs failed" }
    }
    Write-Host "Importing WSL distro '$DistroName' into $BuildRoot\wsl ..."
    wsl.exe --import $DistroName "$BuildRoot\wsl" $tar --version 2
    if ($LASTEXITCODE -ne 0) { throw "wsl --import failed" }
} else {
    Write-Host "WSL distro '$DistroName' already exists."
}

$deps = @(
    # general
    "bash", "curl", "ca-certificates", "git", "rsync", "xz", "zstd", "cpio", "file", "which", "jq",
    "binutils", "openssl", "python3", "util-linux", "kmod",
    # the C++ desktop
    "gcc", "cmake", "ninja", "pkg-config", "gdb", "ccache",
    "libX11-devel", "libXext-devel", "libXrandr-devel", "libXrender-devel", "libXcursor-devel",
    "cairo-devel", "pango-devel", "gdk-pixbuf-devel", "fontconfig-devel", "zlib-devel", "openssl-devel",
    "libvterm-devel", "alsa-lib-devel", "liberation-fonts-ttf",
    # looking at the desktop without a VM
    "xorg-server-xvfb", "xdotool", "ImageMagick", "xauth",
    # the live ISO
    "squashfs-tools", "xorriso", "mtools", "dosfstools", "e2fsprogs", "dracut",
    "grub", "grub-i386-efi", "grub-x86_64-efi", "grub-utils"
) -join " "
wsl.exe -d $DistroName -u root -- sh -c "xbps-install -Syu xbps"
# Right after xbps updates itself, a full update can need a second pass.
wsl.exe -d $DistroName -u root -- sh -c "xbps-install -yu || xbps-install -yu"
wsl.exe -d $DistroName -u root -- sh -c "xbps-install -y $deps"
if ($LASTEXITCODE -ne 0) { throw "package installation failed" }
Write-Host "Build environment '$DistroName' is ready."
