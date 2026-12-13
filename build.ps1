<#
.SYNOPSIS
  Builds the CoffeeOS ISO from Windows.

.DESCRIPTION
  Creates (once) a small WSL2 build distro under -BuildRoot, then runs build/build.sh in it.
  The finished ISO is put in the out folder.

.EXAMPLE
  .\build.ps1                              # everything
  .\build.ps1 -Stage packages,configure,iso   # after changing the desktop or the system files
  .\build.ps1 -Public                      # an ISO you can give away, without Claude Code: out\public
#>
param(
    [string[]]$Stage = @(),
    [switch]$Public,
    [string]$BuildRoot = "D:\CoffeeOS-Build"
)
$ErrorActionPreference = "Continue"
$distro = "CoffeeOS-Build"
$exists = (wsl.exe -l -q) -replace "`0", "" | Where-Object { $_.Trim() -eq $distro }
if (-not $exists) { & "$PSScriptRoot\tools\setup-build-env.ps1" -BuildRoot $BuildRoot -DistroName $distro }

# The key that signs the packages is kept in your Windows profile, so it outlives the distro.
$keys = Join-Path $env:USERPROFILE ".coffeeos"
New-Item -ItemType Directory -Force $keys | Out-Null
$top = (wsl.exe -d $distro -u root --exec wslpath -a "$PSScriptRoot").Trim()
$key = (wsl.exe -d $distro -u root --exec wslpath -a "$keys").Trim() + "/signing-key.pem"
if (-not (Test-Path (Join-Path $keys "signing-key.pem"))) {
    wsl.exe -d $distro -u root --exec env "SIGNING_KEY=$key" bash "$top/packages/build.sh" --keygen
    if ($LASTEXITCODE -ne 0) { throw "making the signing key failed" }
}
wsl.exe -d $distro -u root --exec env "SIGNING_KEY=$key" "PUBLIC=$(if ($Public) { 'yes' } else { 'no' })" bash "$top/build/build.sh" @Stage
if ($LASTEXITCODE -ne 0) { throw "the build failed (see above)" }
