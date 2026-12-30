# nexplay on THESpectrum: a USB stick for it (FAT32), with no PCUAE:
#   E:\nexplay\         nexplay, nexrun, nexplay-start.sh, usb-serial.sh, 48.rom (fetched by Get-Parts.ps1 if it isn't here)
#   E:\ZX-Next-Games\   the games (.nex): put them here, each with its own folder if it comes with one
#
#   powershell -ExecutionPolicy Bypass -File Prepare-Stick.ps1 -Drive E:
#   ... -NextZXOS      also the Next's own system, downloaded from the Spectrum Next's site (Get-NextZXOS.ps1: 69 MB, and
#                      1.1 GB on the stick)
#   ... -UsbShell      also a root shell over USB serial (the console's main-board USB-A socket, an A-to-A cable to a
#                      PC): for tools\specsh.ps1 and specdeploy.ps1. Anyone with a cable in that socket has the
#                      console, which is what it's for; leave it off otherwise.
# The files come from the build (build\arm\nexplay, build\arm\nexrun: build.sh) and console\, or, in a
# package, from a "stick" folder beside this script. Copying again updates them; the games and saves are left alone.
param([Parameter(Mandatory = $true)][string]$Drive, [switch]$UsbShell, [switch]$NextZXOS)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$repo = Split-Path -Parent $here
$Drive = $Drive.TrimEnd('\', ':') + ':'

$src = @{}
$pkg = Join-Path $here 'stick\nexplay'
if (Test-Path "$pkg\nexplay") {
  foreach ($n in 'nexplay', 'nexrun', 'nexplay-start.sh', 'usb-serial.sh', '48.rom') { $src[$n] = Join-Path $pkg $n }
} else {
  $src['nexplay'] = Join-Path $repo 'build\arm\nexplay'
  $src['nexrun'] = Join-Path $repo 'build\arm\nexrun'
  $src['nexplay-start.sh'] = Join-Path $repo 'console\nexplay-start.sh'
  $src['usb-serial.sh'] = Join-Path $repo 'console\usb-serial.sh'
  $src['48.rom'] = Join-Path $repo 'build\48.rom'
}
foreach ($n in 'nexplay', 'nexrun', 'nexplay-start.sh', 'usb-serial.sh') {
  if (-not (Test-Path $src[$n])) { throw "missing: $($src[$n]) (build first: sh build.sh)" }
}

$vol = Get-Volume -DriveLetter $Drive.Substring(0, 1) -ErrorAction SilentlyContinue
if (-not $vol) { throw "no drive $Drive" }
if ($vol.DriveType -ne 'Removable') { Write-Host "  ($Drive is a $($vol.DriveType) drive, not removable: make sure it's the stick)" -ForegroundColor Yellow }
if ($vol.FileSystem -notmatch '^FAT') { throw "$Drive is $($vol.FileSystem): the console reads FAT32 sticks only (format it FAT32 first)" }
Write-Host "Stick $Drive ($($vol.FileSystemLabel), $($vol.FileSystem), $([int]($vol.Size / 1GB)) GB)"

$d = "$Drive\nexplay"
New-Item -ItemType Directory -Force $d, "$Drive\ZX-Next-Games" | Out-Null
if (-not (Test-Path $src['48.rom'])) {
  try { & (Join-Path $here 'Get-Parts.ps1') -Only Rom } catch { Write-Host "  (48.rom couldn't be fetched: $($_.Exception.Message))" -ForegroundColor Yellow }
}
foreach ($n in 'nexplay', 'nexrun', '48.rom') {
  if (Test-Path $src[$n]) { Copy-Item $src[$n] "$d\$n" -Force; Write-Host "  nexplay\$n" }
}
foreach ($n in 'nexplay-start.sh', 'usb-serial.sh') {                 # (LF only: BusyBox's sh fails on CR LF)
  $t = [IO.File]::ReadAllText($src[$n]) -replace "`r`n", "`n"
  [IO.File]::WriteAllText("$d\$n", $t)
  Write-Host "  nexplay\$n"
}
# the USB network adapter's drivers and set-up (in a package, or built here)
$net = Join-Path $pkg 'net'; $netSrc = @{}
if (Test-Path "$pkg\nexplay") { foreach ($n in 'mii.ko', 'usbnet.ko', 'cdc_ether.ko', 'nexnet', 'usb-net.sh') { $netSrc[$n] = Join-Path $net $n } }
else {
  foreach ($n in 'mii.ko', 'usbnet.ko', 'cdc_ether.ko') { $netSrc[$n] = Join-Path $repo "build\usbnet\$n" }
  $netSrc['nexnet'] = Join-Path $repo 'build\nexnet-arm'; $netSrc['usb-net.sh'] = Join-Path $repo 'usbnet\usb-net.sh'
}
if (@($netSrc.Values | Where-Object { -not (Test-Path $_) }).Count -eq 0) {
  New-Item -ItemType Directory -Force "$d\net" | Out-Null
  foreach ($n in 'mii.ko', 'usbnet.ko', 'cdc_ether.ko', 'nexnet') { Copy-Item $netSrc[$n] "$d\net\$n" -Force }
  [IO.File]::WriteAllText("$d\net\usb-net.sh", ([IO.File]::ReadAllText($netSrc['usb-net.sh']) -replace "`r`n", "`n"))
  if (Test-Path "$d\net\trying") { Remove-Item "$d\net\trying" }      # (new drivers: another go)
  Write-Host '  nexplay\net (for a USB network adapter)'
}
if ($UsbShell) { New-Item -ItemType File -Force "$d\usb-serial" | Out-Null; Write-Host '  nexplay\usb-serial (the USB shell: on)' }
elseif (Test-Path "$d\usb-serial") { Remove-Item "$d\usb-serial"; Write-Host '  (the USB shell: off)' }
if (-not (Test-Path $src['48.rom'])) { Write-Host '  (no 48.rom: games made with NextBuild need it in nexplay\, the Sinclair 48K ROM)' -ForegroundColor DarkGray }
if ($NextZXOS) { & (Join-Path $here 'Get-NextZXOS.ps1') -Drive $Drive }
elseif (-not (Test-Path "$Drive\ZX-Next-Games\NextZXOS")) { Write-Host '  (for NextZXOS too, the Next''s own system: run this again with -NextZXOS)' -ForegroundColor DarkGray }
$games = @(Get-ChildItem "$Drive\ZX-Next-Games" -Recurse -Include *.nex -ErrorAction SilentlyContinue).Count
Write-Host "Done. ZX-Next-Games has $games .nex file(s)$(if (-not $games) { ': copy some in' })." -ForegroundColor Green
