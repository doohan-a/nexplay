# nexplay on THESpectrum: fetches the parts this package doesn't have, because they're other people's and aren't ours to
# pass on. Each comes from where it's published, and is checked (SHA-256) before it's used:
#   fes1.fex, u-boot.fex, nanda-C64Maxi-Rescue-v12      to start the console in FEL mode: from PCUAE's FEL kit for
#       THESpectrum (72 MB), on PCUAE's own site. That page opens in your browser and you click its download button;
#       this waits for the file, and takes those three out of it. PCUAE's setup isn't run, and nothing of PCUAE is
#       installed.
#   48.rom      the Sinclair 48K ROM, which games made with NextBuild need: from the Fuse emulator's source on GitHub
#       (Amstrad's copyright; Amstrad allows it to be distributed for emulators).
#
#   powershell -ExecutionPolicy Bypass -File Get-Parts.ps1               what's missing
#   ... -From "C:\...\pcuae-...-setup.exe"      the kit, downloaded already (or a folder it was unpacked to)
#   ... -Only Boot  or  -Only Rom               just those
# Install-TheSpectrum.ps1 and Prepare-Stick.ps1 run this themselves when they need it.
param([string]$From = '', [ValidateSet('All', 'Boot', 'Rom')][string]$Only = 'All', [string]$To = '', [int]$WaitMinutes = 30)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'                                 # (PowerShell 5's progress bar slows downloads)
$here = $PSScriptRoot
$page = 'https://projectcarouselusb.eu/thespectrum-downloads/'
$romUrl = 'https://raw.githubusercontent.com/speccytools/fuse/be08653c4b54c6416de9d4627ea345aac40495d5/roms/48.rom'
$romSum = 'd55daa439b673b0e3f5897f99ac37ecb45f974d1862b4dadb85dec34af99cb42'
$boot = [ordered]@{
  'fes1.fex'                  = 'e88164d1fdcec7bc31b235958981e24753635be0d3367eb42efbbcf4239e0bf6'
  'u-boot.fex'                = '147356df5d349d6dbad99c6af67f6e49c1e225e7d04204d473330fccdd8735e7'
  'nanda-C64Maxi-Rescue-v12'  = '53f566a8ef5a2d10dbc641afc7e6442e38a763c192403690b290302526d42beb'
}
# where they go: fel\ and stick\nexplay\ beside this script in a package; build\ in the repository; or under -To
if ($To) { $felDir = Join-Path $To 'fel'; $romDir = Join-Path $To 'stick\nexplay' }
elseif (Test-Path (Join-Path $here 'stick\nexplay')) { $felDir = Join-Path $here 'fel'; $romDir = Join-Path $here 'stick\nexplay' }
else { $b = Join-Path (Split-Path -Parent $here) 'build'; $felDir = Join-Path $b 'fel'; $romDir = $b }

function Say([string]$t, [string]$c = 'White') { Write-Host $t -ForegroundColor $c }
function Good([string]$f, [string]$sum) { (Test-Path -LiteralPath $f -PathType Leaf) -and ((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash -eq $sum) }
function BootThere { foreach ($n in $boot.Keys) { if (-not (Good (Join-Path $felDir $n) $boot[$n])) { return $false } }; $true }

# the three files out of a folder: $true if they were all there, and right
function FromFolder([string]$dir) {
  $got = @{}
  foreach ($n in $boot.Keys) {
    $f = Get-ChildItem -LiteralPath $dir -Recurse -File -Filter $n -ErrorAction SilentlyContinue | Where-Object { Good $_.FullName $boot[$n] } | Select-Object -First 1
    if (-not $f) { return $false }
    $got[$n] = $f.FullName
  }
  New-Item -ItemType Directory -Force $felDir | Out-Null
  foreach ($n in $boot.Keys) { Copy-Item -LiteralPath $got[$n] (Join-Path $felDir $n) -Force }
  $true
}
# and out of the kit as it's downloaded: an archive that unpacks itself, which Windows' own tar can read
function FromFile([string]$file) {
  $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
  if (-not (Test-Path $tar)) { return $false }
  $tmp = Join-Path ([IO.Path]::GetTempPath()) ('nexplay-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
  New-Item -ItemType Directory $tmp | Out-Null
  try {
    $want = ($boot.Keys | ForEach-Object { "`"*/$_`"" }) -join ' '
    Start-Process $tar -ArgumentList "-xf `"$file`" -C `"$tmp`" $want" -Wait -WindowStyle Hidden      # (the files are checked, whatever it says)
    return (FromFolder $tmp)
  } finally { Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue }
}
function FromEither([string]$p) { if (Test-Path -LiteralPath $p -PathType Container) { FromFolder $p } else { FromFile $p } }

if ($Only -ne 'Rom') {
  Say ''; Say "== The FEL boot files (PCUAE's kit)" Cyan
  if (BootThere) { Say '  already here' Green }
  elseif ($From) {
    if (-not (Test-Path -LiteralPath $From)) { throw "not found: $From" }
    if (-not (FromEither (Resolve-Path -LiteralPath $From).ProviderPath)) { throw "the three boot files aren't in $From, or aren't the ones this was made for (PCUAE's FEL kit for THESpectrum, v5.1.1)" }
    Say "  taken from $From, and checked" Green
  } else {
    $dl = (New-Object -ComObject Shell.Application).Namespace('shell:Downloads').Self.Path
    $tried = @{}; $opened = $false; $done = $false; $until = (Get-Date).AddMinutes($WaitMinutes)
    while (-not $done) {
      # (the kit by its name; a file is tried again if it has grown: a browser may still be writing it)
      $c = @(Get-ChildItem -LiteralPath $dl -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'fel' -and $_.Extension -match '^\.(exe|zip|7z|rar)$' -and $_.Length -gt 10MB } | Sort-Object LastWriteTime -Descending)
      foreach ($f in $c) {
        $k = "$($f.FullName) $($f.Length)"; if ($tried[$k]) { continue }
        $tried[$k] = $true
        Say "  looking in $($f.Name)" DarkGray
        if (FromFile $f.FullName) { Say "  taken from $($f.FullName), and checked" Green; $done = $true; break }
      }
      if ($done) { break }
      if (-not $opened) {
        $opened = $true
        Say "  PCUAE's download page is opening in your browser: $page"
        Say '  Click "DOWNLOAD Fel Mode Menu NOW!" (THESpectrum fel mode nandb flash, 72 MB) and save it in your Downloads'
        Say "  folder. Don't run it: this takes what it needs from it. Waiting up to $WaitMinutes minutes (Ctrl+C stops)..."
        Say '  (Saved somewhere else? Stop this, and run it again with -From "the file".)' DarkGray
        Start-Process $page
      }
      if ((Get-Date) -gt $until) { throw "the kit didn't arrive in $dl. Download it from $page, then: Get-Parts.ps1 -From `"the file`"" }
      Start-Sleep 3
    }
  }
}
if ($Only -ne 'Boot') {
  Say ''; Say '== 48.rom (the Sinclair 48K ROM)' Cyan
  $rom = Join-Path $romDir '48.rom'
  if (Good $rom $romSum) { Say '  already here' Green }
  elseif (Test-Path -LiteralPath $rom) { Say "  there's a different 48.rom at $rom already: left as it is" Yellow }
  else {
    New-Item -ItemType Directory -Force $romDir | Out-Null
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    try {
      Invoke-WebRequest $romUrl -OutFile "$rom.part" -UseBasicParsing
      if (-not (Good "$rom.part" $romSum)) { throw "what came from $romUrl isn't the 48K ROM" }
      Move-Item -LiteralPath "$rom.part" $rom
    } finally { if (Test-Path -LiteralPath "$rom.part") { Remove-Item -LiteralPath "$rom.part" } }
    Say '  downloaded from the Fuse emulator (github.com/speccytools/fuse), and checked' Green
    Say '  It is copyright Amstrad, who allow it to be distributed for emulators; it may not be sold.' DarkGray
  }
}
Say ''
