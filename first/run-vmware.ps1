# run-vmware.ps1 - Run or install FSOS under VMware
#
# Usage:
#   1) Run with the prebuilt hard-disk image:
#        .\run-vmware.ps1
#      (uses output\Auto\FSOS_UEFI.vmx + .vmdk from `fsos.py pack --vmdk`;
#       falls back to legacy output\vmware\image.vmdk + FSOS.vmx)
#
#   2) Graphical install from ISO (like a Windows setup disc):
#        .\run-vmware.ps1 -Iso ..\iso\FSOS.iso
#      creates a new VM (output\vmware-iso\) with an empty disk + the ISO attached,
#      boots into the graphical installer, then after install run
#      .\set-boot-hdd.ps1 to switch the boot order back to the hard disk.

$ErrorActionPreference = 'Stop'

# parse -Iso <path> from $args
$Iso = ""
for ($i = 0; $i -lt $args.Count; $i++) {
    if ($args[$i] -eq '-Iso' -and ($i + 1) -lt $args.Count) {
        $Iso = $args[$i + 1]; $i++
    }
}

function Find-VMware {
    $cands = @(
        "C:\Program Files (x86)\VMware\VMware Workstation\vmware.exe",
        "C:\Program Files\VMware\VMware Workstation\vmware.exe",
        "C:\Program Files (x86)\VMware\VMware Player\vmplayer.exe",
        "C:\Program Files\VMware\VMware Player\vmplayer.exe"
    )
    $found = $cands | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $found) {
        $p = Get-Command vmware.exe, vmplayer.exe -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($p) { $found = $p.Source }
    }
    return $found
}

if ($Iso) {
    if (-not (Test-Path $Iso)) {
        Write-Host "ISO not found: $Iso" -ForegroundColor Red
        Write-Host "Run .\pack_iso.ps1 first to build iso\FSOS.iso" -ForegroundColor Yellow
        exit 1
    }
    $vm = Find-VMware
    if (-not $vm) {
        Write-Host "VMware not detected. Generated the ISO-install VMX under:" -ForegroundColor Yellow
        Write-Host "  output\vmware-iso\" -ForegroundColor Yellow
        Write-Host "Install VMware Workstation/Player, then open FSOS.vmx manually." -ForegroundColor Yellow
        & "$PSScriptRoot\new-vm-from-iso.ps1" -Iso $Iso -NoStart
        exit 0
    }
    Write-Host "Launching VMware and booting from ISO..." -ForegroundColor Cyan
    & "$PSScriptRoot\new-vm-from-iso.ps1" -Iso $Iso
    exit 0
}

# ---- run with the prebuilt hard-disk image ----
# Current canonical artifacts live under output\Auto (UEFI VMDK/VMX produced by
# `fsos.py pack --vmdk`). The legacy output\vmware\image.vmdk + FSOS.vmx pair is
# kept as a fallback for old workspaces.
$autoVmx  = Join-Path $PSScriptRoot "output\Auto\FSOS_UEFI.vmx"
$autoVmdk = Join-Path $PSScriptRoot "output\Auto\FSOS_UEFI.vmdk"
$legacyVmx  = Join-Path $PSScriptRoot "output\vmware\FSOS.vmx"
$legacyVmdk = Join-Path $PSScriptRoot "output\vmware\image.vmdk"

if ((Test-Path $autoVmx) -and (Test-Path $autoVmdk)) {
    $vmx = $autoVmx
} elseif ((Test-Path $legacyVmx) -and (Test-Path $legacyVmdk)) {
    Write-Host "Using legacy output\vmware VM; consider 'fsos.py pack --vmdk' to regenerate output\Auto." -ForegroundColor Yellow
    $vmx = $legacyVmx
} else {
    Write-Host "Missing VM files. Options:" -ForegroundColor Red
    Write-Host "  a) python first/tools/fsos.py pack --vmdk   (produces output\Auto\FSOS_UEFI.vmx)" -ForegroundColor Yellow
    Write-Host "  b) Install from ISO: .\run-vmware.ps1 -Iso ..\iso\FSOS.iso" -ForegroundColor Yellow
    exit 1
}

$vm = Find-VMware
if (-not $vm) {
    Write-Host "VMware Workstation / Player not found." -ForegroundColor Yellow
    Write-Host "1) Download free VMware Player from vmware.com" -ForegroundColor Yellow
    Write-Host "2) Open this file (double-click or File -> Open):" -ForegroundColor Yellow
    Write-Host "   $vmx" -ForegroundColor Yellow
    exit 0
}

Write-Host "Launching $vm" -ForegroundColor Cyan
Write-Host "VM: $vmx" -ForegroundColor Cyan
& $vm $vmx
