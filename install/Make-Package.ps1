# The install package: build\nexplay-thespectrum\ and build\nexplay-thespectrum.zip, everything needed to install
# nexplay on THESpectrum from a stock console: the scripts, the stick's files, and the FEL parts (fel\).
#   powershell -ExecutionPolicy Bypass -File install\Make-Package.ps1
# It has only what may be passed on: the FEL boot files and 48.rom are other people's, and Get-Parts.ps1 fetches them.
#   ... -Private      with those in it, and our rescue system (the console's own firmware): nexplay-thespectrum-private.zip,
#                     for your own use, not for publishing. [-FelKit "...\TheSpectrum-PCUAE-FEL-Mode-for-NANDB"]
# Before it:
#   sh build.sh                                      build\arm\nexplay, nexrun
#   sh install/fel/build-sunxi-fel.sh                build\fel\sunxi-fel.exe (from source)
#   sh usbnet/build-modules.sh ...                   build\usbnet\*.ko, and the three drivers' .c in build\usbnet\src\
#                                                           (and for -Private:)
#   node install/rescue/make-rescue.mjs nanda.img build\rescue\nexplay-rescue.img
#                                                           (nanda.img: a THESpectrum's boot partition, dd if=/dev/nanda)
#   fes1.fex and u-boot.fex in build\fel\ (TheC64 community's FEL builds), or -FelKit to take them from PCUAE's kit
param([switch]$Private, [string]$FelKit = '')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$repo = Split-Path -Parent $here
$out = Join-Path $repo ('build\nexplay-thespectrum' + $(if ($Private) { '-private' }))
$felDir = Join-Path $repo 'build\fel'
if ($FelKit) { foreach ($n in 'fes1.fex', 'u-boot.fex') { Copy-Item (Join-Path $FelKit "boot\$n") $felDir -Force } }
$need = @('build\arm\nexplay', 'build\arm\nexrun', 'build\fel\sunxi-fel.exe', 'build\fel\sunxi-tools-LICENSE.md', 'build\fel\libusb-COPYING', 'build\fel\src\sunxi-tools-1.4.2.zip', 'build\fel\src\libusb-1.0.30.tar.bz2',
  'build\nexnet-arm', 'build\usbnet\mii.ko', 'build\usbnet\usbnet.ko', 'build\usbnet\cdc_ether.ko', 'build\usbnet\src\usbnet.c')
if ($Private) { $need += 'build\fel\fes1.fex', 'build\fel\u-boot.fex', 'build\rescue\nexplay-rescue.img' }
foreach ($f in $need) { if (-not (Test-Path (Join-Path $repo $f))) { throw "missing ${f}: see the top of this script" } }

if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force "$out\stick\nexplay", "$out\fel" | Out-Null
Copy-Item "$here\Install-TheSpectrum.ps1", "$here\Prepare-Stick.ps1", "$here\Get-Parts.ps1", "$here\Get-NextZXOS.ps1", "$here\README.md", "$repo\LICENSE" $out
Copy-Item -Recurse "$here\images" $out                                           # (the guide's pictures)
function Lf([string]$from, [string]$to) { [IO.File]::WriteAllText($to, ([IO.File]::ReadAllText($from) -replace "`r`n", "`n")) }
Lf "$repo\console\S97nexplay" "$out\S97nexplay"
Lf "$repo\console\nexplay-start.sh" "$out\stick\nexplay\nexplay-start.sh"
Lf "$repo\console\usb-serial.sh" "$out\stick\nexplay\usb-serial.sh"
Copy-Item "$repo\build\arm\nexplay", "$repo\build\arm\nexrun" "$out\stick\nexplay"
# the USB network adapter's: the drivers and what sets them up, and their source
$net = "$out\stick\nexplay\net"; New-Item -ItemType Directory -Force $net, "$out\net-source" | Out-Null
Copy-Item "$repo\build\usbnet\mii.ko", "$repo\build\usbnet\usbnet.ko", "$repo\build\usbnet\cdc_ether.ko" $net
Copy-Item "$repo\build\nexnet-arm" "$net\nexnet"
Lf "$repo\usbnet\usb-net.sh" "$net\usb-net.sh"
Copy-Item "$repo\build\usbnet\src\*.c", "$repo\usbnet\nexnet.c" "$out\net-source"
Lf "$repo\usbnet\build-modules.sh" "$out\net-source\build-modules.sh"
Lf "$repo\usbnet\kernel-config" "$out\net-source\kernel-config"
if ($Private -and (Test-Path "$repo\build\48.rom")) { Copy-Item "$repo\build\48.rom" "$out\stick\nexplay" }
foreach ($n in 'sunxi-fel.exe', 'sunxi-tools-LICENSE.md', 'libusb-COPYING') { Copy-Item "$felDir\$n" "$out\fel" }
New-Item -ItemType Directory -Force "$out\fel\source" | Out-Null                # (sunxi-fel's, as its licence asks)
Copy-Item "$felDir\src\sunxi-tools-1.4.2.zip", "$felDir\src\libusb-1.0.30.tar.bz2", "$here\fel\build-sunxi-fel.sh" "$out\fel\source"
if ($Private) { Copy-Item "$felDir\fes1.fex", "$felDir\u-boot.fex", "$repo\build\rescue\nexplay-rescue.img" "$out\fel" }
$third = @'
The parts that aren't nexplay's, and where they come from

sunxi-fel.exe
  linux-sunxi's sunxi-tools v1.4.2 (GPL-2.0, sunxi-tools-LICENSE.md), https://github.com/linux-sunxi/sunxi-tools,
  built with libusb 1.0.30 (LGPL-2.1, libusb-COPYING), https://github.com/libusb/libusb, by nexplay's
  install/fel/build-sunxi-fel.sh, unchanged. The source of both, and that script, are in source\.

mii.ko, usbnet.ko, cdc_ether.ko (stick\nexplay\net\)
  Linux 3.4.39's drivers for USB network adapters (GPL-2.0), unchanged, from Allwinner's kernel source,
  https://github.com/allwinner-zh/linux-3.4-sunxi, built to match the console's kernel. Their source, the kernel's
  settings and how to build them are in net-source\ beside the README.

@@SPLIT@@fes1.fex, u-boot.fex
  The Allwinner H3's DRAM set-up (fes1) and Allwinner's U-Boot 2011.09 (GPL-2.0), as built for FEL boot by TheC64
  community for its FEL-mode rescue boot (v12), and as packaged by PCUAE (Project Carousel USB Anniversary Edition,
  Spannernick and co). Passed on unchanged, with thanks.

nexplay-rescue.img
  THESpectrum's own Linux kernel (3.4.39, GPL-2.0) and boot ramdisk (BusyBox, GPL-2.0; glibc, LGPL; e2fsprogs; and
  the console's NAND driver), as on its boot partition, with /init replaced by nexplay's (install/rescue/init:
  a shell over USB serial instead of starting the system). Made by install/rescue/make-rescue.mjs. The kernel
  and ramdisk are Retro Games Ltd's firmware, unchanged; their sources are theirs and their suppliers' to provide.

The way in (FEL mode, a rescue system in RAM, a boot script of one's own) was shown by TheC64 community's FEL rescue
boot and by PCUAE. Thank you.
'@
$mine, $theirs = $third -split '@@SPLIT@@'
if ($Private) { $third = "NOT FOR PUBLISHING: this copy has files in it that aren't ours to pass on (the last three, and 48.rom).`r`n`r`n" + $mine + $theirs }
else {
  $third = $mine + @'
Not in this package: fetched by Get-Parts.ps1 from where they're published
  fes1.fex, u-boot.fex, nanda-C64Maxi-Rescue-v12
    TheC64 community's FEL-mode rescue boot (v12), from PCUAE's FEL kit for THESpectrum: https://projectcarouselusb.eu
  48.rom
    The Sinclair 48K ROM, copyright Amstrad, who allow it to be distributed for emulators (it may not be sold), from
    the Fuse emulator's source: https://github.com/speccytools/fuse
And by Get-NextZXOS.ps1, if you ask for it
  enNextZX.rom, enNxtmmc.rom, cspect-next-1gb.img
    NextZXOS, the Spectrum Next's system, in its emulator package: https://www.specnext.com/latestdistro/

The way in (FEL mode, a rescue system in RAM, a boot script of one's own) was shown by TheC64 community's FEL rescue
boot and by PCUAE. Thank you.
'@
}
[IO.File]::WriteAllText("$out\fel\THIRD-PARTY.txt", $third)
# in the package the scripts are run from its folder
$readme = (Get-Content "$out\README.md" -Raw) -replace 'install\\', ''
[IO.File]::WriteAllText("$out\README.md", $readme)
$zip = "$out.zip"; if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path "$out\*" -DestinationPath $zip
Get-ChildItem -Recurse $out | Where-Object { -not $_.PSIsContainer } | ForEach-Object { '  ' + $_.FullName.Substring($out.Length + 1) + "  ($($_.Length) bytes)" }
"package: $zip ($([int]((Get-Item $zip).Length / 1KB)) KB)"
