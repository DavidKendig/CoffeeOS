<#
.SYNOPSIS
  Publishes CoffeeOS's packages to its GitHub releases, where every CoffeeOS looks for updates
  when it starts.

.DESCRIPTION
  Raise the number in VERSION, then run this. It builds the packages, signs them, and uploads
  what changed to the "packages" release of the GitHub repository. With -Iso it also makes a
  release named after the version, with the ISO attached.

  Needs GitHub's gh tool, signed in. What it uploads is public. If an upload is interrupted,
  run it again with -SkipBuild.

.EXAMPLE
  .\release.ps1          # an update for installed systems
  .\release.ps1 -Iso     # and an ISO for new ones
#>
param([switch]$Iso, [switch]$SkipBuild)
# gh writes notes to stderr, which "Stop" would take for failures: exit codes are checked instead.
$ErrorActionPreference = "Continue"
$distro = "CoffeeOS-Build"
$version = (Get-Content "$PSScriptRoot\VERSION" -TotalCount 1).Trim()
$config = Get-Content "$PSScriptRoot\build\config.sh" -Raw
$repo = [regex]::Match($config, '(?m)^GITHUB_REPO="([^"]+)"').Groups[1].Value
$tag = [regex]::Match($config, '(?m)^RELEASE_TAG="([^"]+)"').Groups[1].Value
if ($Iso) {
    # The release's source code is what GitHub has, so that has to be what the ISO is made from.
    $commit = git -C $PSScriptRoot rev-parse HEAD
    if (git -C $PSScriptRoot status --porcelain) { throw "Commit your changes first: the release would not have the source of its ISO." }
    gh api "repos/$repo/commits/$commit" --silent *> $null
    if ($LASTEXITCODE -ne 0) { throw "Push your commits first: the release would not have the source of its ISO." }
}
if (-not $SkipBuild) {
    if ($Iso) { & "$PSScriptRoot\build.ps1" -Public } else { & "$PSScriptRoot\build.ps1" -Stage packages }
}

# The package files are on the build distro's own disk; Windows reads them through \\wsl$.
$folder = "\\wsl$\$distro\work\repo"
$files = @(Get-ChildItem $folder -File)
if (-not ($files.Name -contains "x86_64-repodata")) { throw "There are no built packages. Run build.ps1 first." }

gh release view $tag -R $repo *> $null
if ($LASTEXITCODE -ne 0) {
    gh release create $tag -R $repo --prerelease --title "CoffeeOS packages" --notes "The signed packages that CoffeeOS updates itself from. To get CoffeeOS, download the ISO from the latest release instead."
    if ($LASTEXITCODE -ne 0) { throw "the release could not be created" }
}
$assets = @((gh release view $tag -R $repo --json assets | Out-String | ConvertFrom-Json).assets)
if ($LASTEXITCODE -ne 0) { throw "the release could not be read" }
$there = @($assets | ForEach-Object { $_.name })

# A package file never changes once it is published: the index holds its checksum, and every
# CoffeeOS refuses a file that doesn't match. A new build of the same version does differ.
$differ = @($files | Where-Object { $_.Extension -eq ".xbps" -and $there -contains $_.Name } | Where-Object {
    $name = $_.Name
    ($assets | Where-Object { $_.name -eq $name }).digest -ne "sha256:" + (Get-FileHash $_.FullName).Hash.ToLower()
})
if ($differ.Name -like "coffeeos-*") {
    throw "CoffeeOS $version is already published, and this build is different. Raise the number in VERSION and run this again."
}
if ($differ) {
    # The Craft tools and RustDesk carry their makers' version numbers: the published copy stays.
    foreach ($f in $differ) {
        Write-Host "keeping the published $($f.Name)"
        gh release download $tag -R $repo --pattern $f.Name --dir $folder --clobber
        if ($LASTEXITCODE -ne 0) { throw "downloading $($f.Name) failed" }
    }
    & "$PSScriptRoot\build.ps1" -Stage index
    $files = @(Get-ChildItem $folder -File)
}

# Only new names are uploaded. The index goes last, so it never lists a package that isn't there
# yet; old packages go after that.
$new = @($files | Where-Object { $_.Name -ne "x86_64-repodata" -and $there -notcontains $_.Name })
foreach ($f in $new) {
    Write-Host "uploading $($f.Name)"
    gh release upload $tag -R $repo $f.FullName
    if ($LASTEXITCODE -ne 0) { throw "uploading $($f.Name) failed" }
}
gh release upload $tag -R $repo "$folder\x86_64-repodata" --clobber
if ($LASTEXITCODE -ne 0) { throw "uploading the index failed" }
foreach ($old in $there | Where-Object { $files.Name -notcontains $_ }) { gh release delete-asset $tag $old -R $repo -y }

if ($Iso) {
    # Never the one in out: that has Claude Code on it, which only Anthropic may give away.
    $image = "$PSScriptRoot\out\public\CoffeeOS-$version-x86_64.iso"
    if (-not (Test-Path $image)) { throw "There is no ISO to publish. Run build.ps1 -Public first." }
    gh release create "v$version" -R $repo --target $commit --title "CoffeeOS $version" --notes "The CoffeeOS $version live and installation ISO." $image "$image.sha256"
    if ($LASTEXITCODE -ne 0) { throw "the ISO release could not be created" }
}
Write-Host "Published CoffeeOS $version. Running systems update the next time they start."
