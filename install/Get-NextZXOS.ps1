# NextZXOS for nexplay's stick: System/Next's own emulator package, from the Spectrum Next's site, unpacked into
# ZX-Next-Games\NextZXOS\ on the stick (69 MB to download, 1.1 GB there). nexplay's menu then has it first, as NEXTZXOS.
#   powershell -ExecutionPolicy Bypass -File Get-NextZXOS.ps1 -Drive E:
#   ... -From "C:\...\sn-emulator-26.11a.zip"      downloaded already
# Prepare-Stick.ps1 -NextZXOS runs this too. The download is checked (SHA-256) and kept beside this script for next time.
# A card image that's on the stick already is never replaced: what you've saved in NextZXOS is inside it. To have a new
# one, delete or rename it first.
param([Parameter(Mandatory = $true)][string]$Drive, [string]$From = '')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$Drive = $Drive.TrimEnd('\', ':') + ':'
$name = 'sn-emulator-26.11a.zip'
$url = "https://downloads.specnext.com/distro/26.11a/$name"
$sum = '0245d847da440155fb6f55d6cfadc64c0158118d7cea98066395d68f93fb3ab0'
$files = [ordered]@{                                                     # (the card last: it's what nexplay looks for)
  'enNextZX.rom'        = '6f7fcd3579e84e390bcdf89907b78f90a01aa848b25fe7807f80c66b3aa69d5e'
  'enNxtmmc.rom'        = '51854634758ddace36d5fc8b81f5e97a34c0538c511bc895bb9821c463235e84'
  'cspect-next-1gb.img' = 'e2b635a27703741ef20bfb4597f3a2dd46257af175fa44ddd8f0b9dba8408b23'
}
$keep = if (Test-Path (Join-Path $here 'stick\nexplay')) { $here } else { Join-Path (Split-Path -Parent $here) 'build' }

function Say([string]$t, [string]$c = 'White') { Write-Host $t -ForegroundColor $c }
function Good([string]$f, [string]$s) { (Test-Path -LiteralPath $f -PathType Leaf) -and ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash -eq $s) }
# a stream into a file, saying how far it has got
function Pour($in, [string]$to, [long]$total, [string]$what) {
  $out = [IO.File]::Create($to)
  try {
    $buf = New-Object byte[] (1MB); $done = 0L; $said = -1
    while (($k = $in.Read($buf, 0, $buf.Length)) -gt 0) {
      $out.Write($buf, 0, $k); $done += $k
      $pc = if ($total -gt 0) { [int][math]::Floor(100 * $done / $total) } else { 0 }
      if ($pc -ne $said) { $said = $pc; Write-Host "`r  ${what}: $pc% of $([int]($total / 1MB)) MB " -NoNewline }
    }
    $out.Flush($true)                                                    # (really on the stick, not waiting in Windows)
  } finally { $out.Close(); Write-Host '' }
}

Say ''; Say '== NextZXOS (the Spectrum Next''s own system)' Cyan
if (-not (Test-Path "$Drive\")) { throw "no drive $Drive" }
$dir = "$Drive\ZX-Next-Games\NextZXOS"
$img = @(Get-ChildItem -Path $dir -Filter *.img -ErrorAction SilentlyContinue)
if ($img.Count -and (Test-Path "$dir\enNextZX.rom") -and (Test-Path "$dir\enNxtmmc.rom")) { Say "  already on the stick ($($img[0].FullName)): left as it is" Green; return }
$need = if ($img.Count) { 1MB } else { 1100MB }
if ((Get-Volume -DriveLetter $Drive.Substring(0, 1)).SizeRemaining -lt $need) { throw "not enough room on ${Drive}: NextZXOS needs 1.1 GB" }

# the package: given, kept from last time, or downloaded
if ($From) {
  if (-not (Good $From $sum)) { throw "$From isn't there, or isn't $name as it was published" }
  $zip = (Resolve-Path -LiteralPath $From).ProviderPath
} else {
  $zip = Join-Path $keep $name
  if (Good $zip $sum) { Say "  $name is here already" }
  else {
    New-Item -ItemType Directory -Force $keep | Out-Null
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    try {
      $r = [Net.WebRequest]::Create($url).GetResponse()
      try { Pour $r.GetResponseStream() "$zip.part" $r.ContentLength 'downloading from specnext.com' } finally { $r.Close() }
      if (-not (Good "$zip.part" $sum)) { throw 'the download isn''t the file it should be' }
      Move-Item -LiteralPath "$zip.part" $zip -Force
    } catch {
      throw "NextZXOS couldn't be downloaded ($($_.Exception.Message)). Its page is https://www.specnext.com/latestdistro/ (the emulator package): this needs $name from there, with -From `"the file`""
    } finally { if (Test-Path -LiteralPath "$zip.part") { Remove-Item -LiteralPath "$zip.part" } }
  }
}

# on to the stick, each under another name until it's whole
Add-Type -AssemblyName System.IO.Compression.FileSystem
New-Item -ItemType Directory -Force $dir | Out-Null
$z = [IO.Compression.ZipFile]::OpenRead($zip)
try {
  foreach ($n in $files.Keys) {
    if (($n -like '*.img' -and $img.Count) -or (Test-Path "$dir\$n")) { Say "  ${n}: there already, left as it is"; continue }
    $e = $z.GetEntry($n); $s = $e.Open()
    try {
      try { Pour $s "$dir\$n.part" $e.Length "writing $n" } finally { $s.Close() }
      if ($n -like '*.img') { Say '  checking it...' }
      if (-not (Good "$dir\$n.part" $files[$n])) { throw "$n didn't arrive whole on the stick: try again, or another stick" }
      Move-Item -LiteralPath "$dir\$n.part" "$dir\$n"
    } finally { if (Test-Path -LiteralPath "$dir\$n.part") { Remove-Item -LiteralPath "$dir\$n.part" } }
  }
} finally { $z.Dispose() }
Say '  NextZXOS is on the stick: NEXTZXOS, first in nexplay''s menu' Green
