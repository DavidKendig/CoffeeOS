<#
.SYNOPSIS
  Creates a VirtualBox machine for CoffeeOS: the ISO in its drive, and an empty disk to install on.

.EXAMPLE
  .\tools\create-vm.ps1 -Start
  .\tools\create-vm.ps1 -Name "CoffeeOS (EFI)" -Efi -MemoryMB 2048
#>
param(
    [string]$Iso = "",
    [string]$Name = "CoffeeOS",
    [int]$MemoryMB = 3072,   # 1024 runs the desktop; the Craft tools like more
    [int]$Cpus = 4,
    [int]$DiskGB = 24,       # grows as it fills
    [string]$Folder = "",    # where the machine is kept; VirtualBox's own folder when empty
    [int]$SshPort = 2222,    # localhost:2222 reaches the machine's SSH server once it is on
    [switch]$Efi,            # UEFI firmware instead of BIOS; CoffeeOS starts on both
    [switch]$Start
)
$ErrorActionPreference = "Stop"
$vbox = (Get-Command VBoxManage.exe -ErrorAction SilentlyContinue).Source
if (-not $vbox) { $vbox = Join-Path $env:ProgramFiles "Oracle\VirtualBox\VBoxManage.exe" }
if (-not (Test-Path $vbox)) { throw "VirtualBox is not installed (https://www.virtualbox.org)" }
if (-not $Iso) {
    $Iso = Get-ChildItem (Join-Path $PSScriptRoot "..\out\CoffeeOS-*.iso") -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $Iso -or -not (Test-Path $Iso)) { throw "There is no ISO yet: run build.ps1, or pass -Iso" }
$Iso = (Resolve-Path $Iso).Path

function VBox {
    # VBoxManage shows its progress on stderr, which "Stop" would take for a failure.
    $ErrorActionPreference = "Continue"
    & $vbox @args
    if ($LASTEXITCODE -ne 0) { throw "VBoxManage $($args[0]) failed" }
}

$create = @("createvm", "--name", $Name, "--ostype", "Linux_64", "--register")
if ($Folder) { $create += @("--basefolder", $Folder) }
VBox @create
VBox modifyvm $Name --memory $MemoryMB --cpus $Cpus --firmware $(if ($Efi) { "efi" } else { "bios" }) `
    --graphicscontroller vmsvga --vram 64 --mouse usbtablet --usb-xhci on --rtc-use-utc on `
    --audio-driver default --audio-controller hda --audio-enabled on --audio-out on `
    --clipboard-mode bidirectional --nic1 nat --natpf1 "ssh,tcp,127.0.0.1,$SshPort,,22" `
    --boot1 disk --boot2 dvd --boot3 none --boot4 none
# While Windows uses its own hypervisor (WSL, Memory Integrity), VirtualBox runs in a slower mode that
# now and then corrupts a guest as it talks to emulated hardware. This card needs the least of that.
VBox modifyvm $Name --nic-type1 virtio
$config = (& $vbox showvminfo $Name --machinereadable | Select-String '^CfgFile="(.*)"').Matches[0].Groups[1].Value -replace '\\\\', '\'
$disk = Join-Path (Split-Path $config) "$Name.vdi"
VBox createmedium disk --filename $disk --size ($DiskGB * 1024)
VBox storagectl $Name --name SATA --add sata --controller IntelAhci --portcount 2
VBox storageattach $Name --storagectl SATA --port 0 --device 0 --type hdd --medium $disk
VBox storageattach $Name --storagectl SATA --port 1 --device 0 --type dvddrive --medium $Iso
Write-Host "Created '$Name' with $Iso"
if ($Start) { VBox startvm $Name }
