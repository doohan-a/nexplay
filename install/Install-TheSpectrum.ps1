# nexplay on THESpectrum: puts nexplay's boot script (S97nexplay) on the console's NAND, from a stock console, with no
# PCUAE. The console is started in FEL mode (its FEL button held as it gets power, the PC on its USB-A socket); sunxi-fel
# loads a small rescue system into its RAM (THESpectrum's own kernel and boot ramdisk, with a root shell over USB
# serial in place of the system); through that shell this script mounts the console's system partition, adds the one
# file (or takes it away: -Uninstall) and checks it. Nothing else on the console changes. See README.md beside it.
#
#   powershell -ExecutionPolicy Bypass -File Install-TheSpectrum.ps1
#   ... -Uninstall          S97nexplay taken off the NAND again
#   ... -SkipFel -Port COM7 the rescue system already running (its shell on COM7): just the NAND part
#   ... -FelKit "C:\...\TheSpectrum-PCUAE-FEL-Mode-for-NANDB"   PCUAE's FEL kit instead (its sunxi-fel and TheC64
#                           community's rescue system, which also shares the NAND as two drives: cancel Windows' offer
#                           to format them)
#   ... -TestShell -Port COM5   (for testing this script: the file sent to /tmp of a console already running nexplay
#                               with its USB shell, and checked; nothing installed)
#
# The parts (in fel\ beside this script, in the package; build\fel and build\rescue in the repository):
#   sunxi-fel.exe        linux-sunxi's FEL tool, built from source (install\fel\build-sunxi-fel.sh)
#   fes1.fex, u-boot.fex the H3's DRAM set-up and Allwinner's U-Boot as TheC64 community built them for FEL boot
#   the rescue system    nexplay-rescue.img (install\rescue\make-rescue.mjs, from THESpectrum's boot partition) if
#                        it's there, or TheC64 community's, nanda-C64Maxi-Rescue-v12
# The last three aren't in the package: Get-Parts.ps1 fetches them from PCUAE's kit, and is run here if they're missing.
# With thanks to PCUAE (Spannernick and co), who showed the way in, to TheC64 community (the FEL rescue boot, and its
# fes1 and u-boot), and to linux-sunxi (sunxi-fel).
param([string]$FelKit = '', [switch]$Uninstall, [switch]$SkipFel, [switch]$TestShell, [string]$Port = '')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$s97 = Join-Path (Split-Path -Parent $here) 'console\S97nexplay'
if (-not (Test-Path $s97)) { $s97 = Join-Path $here 'S97nexplay' }          # (a copy beside this script, in a package)
if (-not (Test-Path $s97)) { throw "S97nexplay not found (console\S97nexplay, or beside this script)" }

function Say([string]$t, [string]$c = 'White') { Write-Host $t -ForegroundColor $c }
function Step([string]$t) { Write-Host ''; Write-Host "== $t" -ForegroundColor Cyan }
function UsbComPorts { @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\((COM\d+)\)' -and $_.PNPDeviceID -like 'USB\*' } | ForEach-Object { [regex]::Match($_.Name, 'COM\d+').Value }) }
function UsbDevices { @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -like 'USB\*' }) }
# Zadig, which installs USB drivers: the one beside this script, or downloaded if the answer's yes; then waited for
function RunZadig {
  $zadig = Get-ChildItem -Path (Join-Path $here 'zadig*.exe') -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $zadig -and (Read-Host '  Download Zadig from github.com/pbatard/libwdi now? (y/n)') -match '^y') {
    $rel = Invoke-RestMethod 'https://api.github.com/repos/pbatard/libwdi/releases/latest' -UseBasicParsing
    $asset = $rel.assets | Where-Object { $_.name -match '^zadig-[\d.]+\.exe$' } | Select-Object -First 1
    if (-not $asset) { throw 'no Zadig in libwdi''s latest release: get it from https://zadig.akeo.ie' }
    $zp = Join-Path $here $asset.name
    Invoke-WebRequest $asset.browser_download_url -OutFile $zp -UseBasicParsing
    Say "  $($asset.name) ($([int]((Get-Item $zp).Length / 1KB)) KB)"; $zadig = Get-Item $zp
  }
  if ($zadig) { Say '  Starting Zadig: install the driver, close it, and this goes on by itself.'; Start-Process $zadig.FullName -Wait }
}

# ---------------------------------------------------------------------------------------------------------------------
# 1. FEL: the rescue system into the console's RAM
# ---------------------------------------------------------------------------------------------------------------------
if (-not $SkipFel -and -not $TestShell) {
  if ($FelKit) {                                                         # (PCUAE's kit, as it is)
    $fel = Join-Path $FelKit 'windows\sunxi-fel.exe'
    $fes1 = Join-Path $FelKit 'boot\fes1.fex'; $uboot = Join-Path $FelKit 'boot\u-boot.fex'
    $rescue = Join-Path $FelKit 'boot\nanda-C64Maxi-Rescue-v12'
  } else {                                                               # (ours: in the package, or the repository's build)
    $dirs = @(Join-Path $here 'fel')
    if (-not (Test-Path (Join-Path $here 'fel\sunxi-fel.exe'))) { $dirs = @((Join-Path $here '..\build\fel'), (Join-Path $here '..\build\rescue')) }
    function Find([string]$n) { foreach ($d in $dirs) { if (Test-Path (Join-Path $d $n)) { return $true } }; $false }
    if (-not ((Find 'fes1.fex') -and (Find 'u-boot.fex') -and ((Find 'nexplay-rescue.img') -or (Find 'nanda-C64Maxi-Rescue-v12')))) {
      Say 'The boot files for FEL mode are needed first (Get-Parts.ps1).'
      & (Join-Path $here 'Get-Parts.ps1') -Only Boot
    }
    function Part([string]$n) { foreach ($d in $dirs) { $f = Join-Path $d $n; if (Test-Path $f) { return (Resolve-Path $f).Path } }; throw "missing: $n (in fel\ beside this script)" }
    $fel = Part 'sunxi-fel.exe'; $fes1 = Part 'fes1.fex'; $uboot = Part 'u-boot.fex'; $rescue = Part $(if (Find 'nexplay-rescue.img') { 'nexplay-rescue.img' } else { 'nanda-C64Maxi-Rescue-v12' })
  }
  foreach ($f in @($fel, $fes1, $uboot, $rescue)) { if (-not (Test-Path $f)) { throw "missing: $f" } }

  Step 'Looking for the console in FEL mode'
  $before = UsbComPorts
  $devBefore = @(UsbDevices | ForEach-Object { $_.PNPDeviceID })
  $felId = 'USB\VID_1F3A&PID_EFE8*'
  $found = $false; $driverSaid = $false; $seen = 0
  for ($i = 0; $i -lt 150 -and -not $found; $i++) {
    $l = (cmd /c "`"$fel`" ver 2>&1" | Out-String).Trim()           # (through cmd: PowerShell 5 makes stderr errors)
    if ($LASTEXITCODE -eq 0 -and $l -match 'AWUSBFEX') { $found = $true; Say "  $l" Green; break }
    if ($i -eq 0) {
      Say '  Not found yet. With the console off, its case open and nothing plugged in: press its FEL button and hold it; plug'
      Say '  the USB-A to USB-A cable from the PC into its USB socket next to HDMI, then its power (USB-C); and keep holding for'
      Say '  5 seconds more. Waiting up to 5 minutes...'
    }
    $there = @(UsbDevices | Where-Object { $_.PNPDeviceID -like $felId }).Count
    $seen = if ($there) { $seen + 1 } else { 0 }
    if (-not $driverSaid -and ($l -match 'ERROR -12|not supported|LIBUSB_ERROR|access' -or $seen -ge 3)) {
      # the console is there, but Windows has no driver for FEL mode yet: Zadig puts WinUSB on it (once). (Whatever
      # sunxi-fel says of it: with some drivers it only says it found nothing)
      $driverSaid = $true
      Say "  ($l)" DarkGray
      Say '  The console is there but Windows has no driver for it yet. Zadig (from its author''s GitHub releases) installs' Yellow
      Say '  one: in Zadig choose Options > List All Devices, pick the device with USB ID 1F3A EFE8, WinUSB, Install Driver.' Yellow
      RunZadig
    }
    Start-Sleep 2
  }
  if (-not $found) { throw 'no console in FEL mode found' }
  Step 'Starting the rescue system (in the console''s RAM: nothing is written yet)'
  & $fel -p -v write 0x2000 $fes1; if ($LASTEXITCODE) { throw 'sunxi-fel: writing fes1 failed' }
  & $fel exec 0x2000; if ($LASTEXITCODE) { throw 'sunxi-fel: starting fes1 failed' }
  Start-Sleep 1
  & $fel -v -p write 0x4a000000 $uboot write 0x40007800 $rescue; if ($LASTEXITCODE) { throw 'sunxi-fel: writing u-boot and the rescue system failed' }
  & $fel -v -p exec 0x4a000000; if ($LASTEXITCODE) { throw 'sunxi-fel: starting u-boot failed' }
  Step 'Waiting for the rescue system''s USB serial port (up to 5 minutes)'
  if ($rescue -like '*C64Maxi*') { Say '  Windows may also show two new drives and offer to format them: click CANCEL. Never format them.' Yellow }
  if (-not $Port) {
    $driverSaid = $false; $seen = 0
    for ($i = 0; $i -lt 150 -and -not $Port; $i++) {
      Start-Sleep 2
      $new = @(UsbComPorts | Where-Object { $before -notcontains $_ })
      if ($new.Count) { $Port = $new[0]; break }
      # a new device that Windows can't start, and still can't after a while: it found no driver for the port by itself
      $bad = @(UsbDevices | Where-Object { $_.ConfigManagerErrorCode -and $devBefore -notcontains $_.PNPDeviceID -and $_.PNPDeviceID -notlike $felId })
      $seen = if ($bad.Count) { $seen + 1 } else { 0 }
      if (-not $driverSaid -and $seen -ge 6) {
        $driverSaid = $true
        Say '  The rescue system is running, but Windows has no driver for its serial port:' Yellow
        foreach ($d in $bad) { Say "    $($d.Name)   USB ID $([regex]::Replace($d.PNPDeviceID, '^USB\\VID_(\w{4})&PID_(\w{4})(?:.*?MI_(\w\w))?.*$', { param($m) $m.Groups[1].Value + ' ' + $m.Groups[2].Value + $(if ($m.Groups[3].Success) { ' (Interface ' + [Convert]::ToInt32($m.Groups[3].Value, 16) + ')' }) }))" Yellow }
        Say '  Zadig can install one: choose Options > List All Devices, pick the device with that USB ID, press the small arrows' Yellow
        Say '  until the box beside them says "USB Serial (CDC)", then Install Driver. Leave the console on meanwhile.' Yellow
        RunZadig
      }
    }
    if (-not $Port) {
      Say '  No serial port appeared. While the console is still on, look in Device Manager: under "Ports (COM & LPT)" for a USB' Yellow
      Say '  serial port, or under "Other devices" for one with no driver (see "If something goes wrong" in README.md). Once it' Yellow
      Say "  has a COM number, go on from here with: Install-TheSpectrum.ps1 -SkipFel -Port COMn$(if ($Uninstall) { ' -Uninstall' })" Yellow
      throw 'the rescue system''s serial port didn''t appear'
    }
  }
  Say "  $Port" Green
  Start-Sleep 3
}
if (-not $Port) { $p = UsbComPorts; if ($p.Count) { $Port = $p[0] } else { throw 'no USB serial port: -Port COMn' } }

# ---------------------------------------------------------------------------------------------------------------------
# the console's shell, over the serial port: a command, its output, its exit status (the rescue system's shell echoes
# what it's sent; the marker's own echo has "$?" in it, where its output has a number, so the two aren't confused)
# ---------------------------------------------------------------------------------------------------------------------
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.ReadTimeout = 500; $sp.WriteTimeout = 10000; $sp.NewLine = "`n"; $sp.DtrEnable = $true; $sp.RtsEnable = $true
$sp.Open()
function Sh([string]$cmd, [int]$secs = 30) {
  $sp.DiscardInBuffer()
  $id = [guid]::NewGuid().ToString('N').Substring(0, 8)
  $sp.Write("$cmd; echo __rc_${id}_`$?_ok`n")
  $out = New-Object System.Collections.ArrayList
  $until = (Get-Date).AddSeconds($secs)
  while ((Get-Date) -lt $until) {
    try { $line = $sp.ReadLine().TrimEnd("`r") } catch [TimeoutException] { continue }
    $m = [regex]::Match($line, "__rc_${id}_(\d+)_ok")
    if ($m.Success) { return @{ rc = [int]$m.Groups[1].Value; out = @($out) } }
    if ($line -match "__rc_${id}_") { continue }                   # (the echo of the command)
    [void]$out.Add($line)
  }
  throw "no answer from the console within $secs s to: $cmd"
}
function ShOk([string]$cmd, [int]$secs = 30) { $r = Sh $cmd $secs; if ($r.rc) { throw "on the console, failed ($($r.rc)): $cmd`n$($r.out -join "`n")" }; $r.out }
# a file across: printf with every byte in octal (the rescue system has no base64), 150 bytes a line, then its MD5
function SendFile([byte[]]$bytes, [string]$to) {
  [void](ShOk "rm -f '$to'")
  for ($i = 0; $i -lt $bytes.Length; $i += 150) {
    $n = [Math]::Min(150, $bytes.Length - $i)
    $sb = New-Object System.Text.StringBuilder
    for ($j = 0; $j -lt $n; $j++) { [void]$sb.Append('\').Append([Convert]::ToString($bytes[$i + $j], 8).PadLeft(3, '0')) }
    [void](ShOk "printf '$($sb.ToString())' >> '$to'")
  }
  $md5 = ([System.BitConverter]::ToString((New-Object System.Security.Cryptography.MD5CryptoServiceProvider).ComputeHash($bytes)) -replace '-', '').ToLower()
  $got = (ShOk "md5sum '$to'") -join ' '
  if ($got -notmatch $md5) { throw "the file didn't arrive whole ($to): $got, not $md5" }
  $md5
}

try {
  Step "The console's shell ($Port)"
  $sp.Write("`n"); Start-Sleep 1
  $ok = $false
  for ($i = 0; $i -lt 10 -and -not $ok; $i++) { try { [void](ShOk 'true' 5); $ok = $true } catch { Start-Sleep 1 } }
  if (-not $ok) { throw "no shell answering on $Port" }
  Say '  answering' Green
  $script = [IO.File]::ReadAllText($s97) -replace "`r`n", "`n"            # (LF only: BusyBox's sh fails on CR LF)
  $bytes = [Text.Encoding]::ASCII.GetBytes($script)

  if ($TestShell) {
    Step 'Test: S97nexplay across to /tmp/S97nexplay.test (nothing installed)'
    $md5 = SendFile $bytes '/tmp/S97nexplay.test'
    Say "  arrived whole (md5 $md5)" Green
    (ShOk 'sh -n /tmp/S97nexplay.test && echo "  syntax ok"; rm -f /tmp/S97nexplay.test') | ForEach-Object { Say $_ }
    return
  }

  Step 'The console''s system partition (nandb)'
  (ShOk 'cat /proc/partitions') | Where-Object { $_ -match 'nand' } | ForEach-Object { Say "  $_" DarkGray }
  [void](ShOk 'test -b /dev/nandb')
  [void](ShOk 'mkdir -p /tmp/nb; grep -q " /tmp/nb " /proc/mounts || mount -t ext4 /dev/nandb /tmp/nb' 60)
  $r = Sh 'test -x /tmp/nb/etc/init.d/rcS && test -x /tmp/nb/usr/bin/skyline'
  if ($r.rc) { [void](Sh 'umount /tmp/nb'); throw 'this isn''t THESpectrum''s system partition (no rcS and skyline there): nothing changed' }
  Say '  mounted: THESpectrum''s firmware is there' Green
  if ($Uninstall) {
    Step 'Taking S97nexplay off'
    [void](ShOk 'rm -f /tmp/nb/etc/init.d/S97nexplay /tmp/nb/etc/init.d/.S97nexplay.new')
  } else {
    Step 'Adding /etc/init.d/S97nexplay'
    $md5 = SendFile $bytes '/tmp/nb/etc/init.d/.S97nexplay.new'
    [void](ShOk 'sh -n /tmp/nb/etc/init.d/.S97nexplay.new && chmod 755 /tmp/nb/etc/init.d/.S97nexplay.new && mv /tmp/nb/etc/init.d/.S97nexplay.new /tmp/nb/etc/init.d/S97nexplay')
    Say "  written and checked (md5 $md5)" Green
  }
  Say '  /etc/init.d now:'
  (ShOk 'ls -l /tmp/nb/etc/init.d') | ForEach-Object { Say "    $_" DarkGray }
  Step 'Finishing'
  [void](ShOk 'sync; umount /tmp/nb; sync' 60)
  Say '  unmounted and synced' Green
  Write-Host ''
  if ($Uninstall) { Say 'Done: S97nexplay is off the console. Switch the console off; it boots as before.' Green }
  else {
    Say 'Done. Switch the console off (wait a few seconds), unplug the PC, put the case back together, then boot it with' Green
    Say 'a stick prepared by Prepare-Stick.ps1. With no stick (or a file named nexplay-off on it) it boots as before.' Green
  }
} finally { $sp.Close() }
