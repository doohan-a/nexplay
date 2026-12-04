# nexplay's fast boot on TheSpectrum (console/S97nexplay), put on the console's NAND or taken off it, over the USB
# serial link (tools/specsh.ps1):
#   & tools/specfastboot.ps1              is it there, and the last boot's log
#   & tools/specfastboot.ps1 -Install     /etc/init.d/S97nexplay on the NAND (the only file it adds there)
#   & tools/specfastboot.ps1 -Remove      taken off again: the boot is PCUAE's (or the stock menu) as before
#   & tools/specfastboot.ps1 -Reboot      (with either, or alone) the console restarted after (reboot -f: its
#                                                init takes "reboot" and does nothing)
# With it there, a file named use-pcuae at the top of the stick has PCUAE boot instead, for that stick.
param([switch]$Install, [switch]$Remove, [switch]$Reboot, [string]$Port = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$sh = Join-Path $PSScriptRoot 'specsh.ps1'
function On([string]$cmd, [int]$t = 30) { if ($Port) { & $sh -Port $Port -Timeout $t $cmd } else { & $sh -Timeout $t $cmd } }

if ($Install) {
  New-Item -ItemType Directory -Force build/lf | Out-Null
  $txt = (Get-Content console/S97nexplay -Raw) -replace "`r`n", "`n"     # (LF: BusyBox's sh fails on CR LF)
  [IO.File]::WriteAllText((Join-Path $root 'build/lf/S97nexplay'), $txt)
  if ($Port) { & $sh -Port $Port -Put build/lf/S97nexplay /tmp/S97nexplay | Select-Object -First 1 } else { & $sh -Put build/lf/S97nexplay /tmp/S97nexplay | Select-Object -First 1 }
  On 'sh -n /tmp/S97nexplay && mount -o remount,rw / && cp /tmp/S97nexplay /etc/init.d/S97nexplay && chmod 755 /etc/init.d/S97nexplay && sync; mount -o remount,ro /; md5sum /etc/init.d/S97nexplay'
}
if ($Remove) {
  On 'mount -o remount,rw / && rm -f /etc/init.d/S97nexplay && sync; mount -o remount,ro /; ls /etc/init.d'
}
if (-not $Install -and -not $Remove) {
  On 'ls -l /etc/init.d/S97nexplay 2>&1; ls /tmp/pcu/use-pcuae 2>/dev/null && echo "(use-pcuae on the stick: PCUAE boots)"; cat /tmp/nexplay-boot.txt 2>/dev/null; grep "^menu:" /tmp/pcu/nexplay-log.txt 2>/dev/null | tail -1'
}
if ($Reboot) {
  On 'sync; mount -o remount,ro /tmp/pcu 2>/dev/null; sync; (sleep 1; reboot -f) > /dev/null 2>&1 & echo rebooting'
}
