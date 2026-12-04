# Build, put on TheSpectrum, run, and look: over the USB serial link (tools/specsh.ps1, console/usb-serial.sh).
#   & tools/specdeploy.ps1                                   build; copy what changed; restart nexplay if it did
#   & tools/specdeploy.ps1 -Game ATICATAC.NEX -Wait 40       ... then play that game, and after 40 s report
#   & tools/specdeploy.ps1 -NoBuild -Game GAME.NEX -Keys space,space -Wait 20
#   & tools/specdeploy.ps1 -NoBuild -Type '10 PRINT "HI"\n' -Wait 8   text typed on the Spectrum's keys (\n: ENTER)
# A game is a path from ZX-Next-Games (or a whole path on the console). -Keys are Spectrum keys (as nexrun names them)
# tapped -KeyGap seconds apart once the game has started. The report: the picture then (build/shots/remote.png) and
# the speed lines the log has for the game. nexplay takes commands from /tmp/nexplay-cmd (see nexplay.c: remoteCheck);
# a nexplay copied across restarts on its own ("restart": nexplay-start.sh starts it again).
param([string]$Game = '', [switch]$NoBuild, [switch]$Restart, [int]$Wait = 30, [string[]]$Keys = @(), [int]$KeyGap = 3, [string[]]$Type = @(),
      [string]$Shot = 'build/shots/remote.ppm', [string]$Port = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot          # (tools -> the repository)
Set-Location $root
$sh = Join-Path $PSScriptRoot 'specsh.ps1'
function On([string]$cmd, [int]$t = 20) { if ($Port) { & $sh -Port $Port -Timeout $t $cmd } else { & $sh -Timeout $t $cmd } }
function Cmd([string]$line) { $q = $line.Replace("'", "'\''"); [void](On "echo '$q' >> /tmp/nexplay-cmd") }
# nexplay's folder on the stick: nexplay/ at the top (install), or PCUAE's Modes/ZEsarUX_Mode/nexplay/
$D = "$(On 'if [ -e /tmp/pcu/nexplay/nexplay-start.sh ]; then echo /tmp/pcu/nexplay; else echo /tmp/pcu/Modes/ZEsarUX_Mode/nexplay; fi')".Trim()

if (-not $NoBuild) {
  Write-Host '--- building'
  & 'C:\Program Files\Git\bin\bash.exe' -c "cd '$($root -replace '\\','/')' && mkdir -p build && bash build.sh > build/build.log 2>&1; r=`$?; grep -E 'error|warning' build/build.log | grep -v nexwin.exe; exit `$r"
  if ($LASTEXITCODE -ne 0) { throw 'the build failed (build/build.log): nothing copied' }
}

Write-Host '--- copying what changed'
$files = @(@('build/arm/nexplay', "$D/nexplay"), @('build/arm/nexrun', "$D/nexrun"),
           @('console/nexplay-start.sh', "$D/nexplay-start.sh"), @('console/usb-serial.sh', "$D/usb-serial.sh"))
# the scripts go with LF line ends whatever the checkout has (BusyBox's sh fails on CR LF, and nexplay wouldn't start):
# a copy in build/lf/ is what's compared and sent
New-Item -ItemType Directory -Force 'build/lf' | Out-Null
foreach ($f in $files) {
  if ($f[0] -like '*.sh') {
    $lf = Join-Path 'build/lf' (Split-Path -Leaf $f[0])
    [IO.File]::WriteAllText((Join-Path $root $lf), ([IO.File]::ReadAllText((Join-Path $root $f[0])) -replace "`r`n", "`n"))
    $f[0] = $lf
  }
}
$there = @{}
foreach ($l in (On ("md5sum " + (($files | ForEach-Object { "'$($_[1])'" }) -join ' ') + " 2>/dev/null; true")) -split "`n") {
  $p = $l.Trim() -split '\s+'; if ($p.Count -ge 2) { $there[$p[1]] = $p[0] }
}
[void](On "echo --- remote run >> /tmp/pcu/nexplay-log.txt")      # (the log from here on is this run's)
$newPlayer = $false
foreach ($f in $files) {
  $mine = (Get-FileHash $f[0] -Algorithm MD5).Hash.ToLower()
  if ($there[$f[1]] -eq $mine) { Write-Host "  $($f[0]): the same"; continue }
  if ($Port) { & $sh -Port $Port -Put $f[0] $f[1] | Select-Object -First 1 } else { & $sh -Put $f[0] $f[1] | Select-Object -First 1 }
  if ($f[0] -eq 'build/arm/nexplay') { $newPlayer = $true }
}
if ($newPlayer -or $Restart) {
  Write-Host '--- restarting nexplay'
  Cmd 'restart'; Start-Sleep -Seconds 5
}
if ($Game) {
  $path = if ($Game.StartsWith('/')) { $Game } else { "/tmp/pcu/ZX-Next-Games/$Game" }
  Write-Host "--- playing $path"
  Cmd "play $path"
  foreach ($k in $Keys) { Start-Sleep -Seconds $KeyGap; Cmd "key $k" }
}
if ($Type) {                     # (nexplay queues it: a key each 8 frames, 40 after ENTER; the picture once it's typed)
  $ms = 0; foreach ($t in $Type) { Cmd "type $t"; $nl = ([regex]::Matches($t, '\\n')).Count; $np = ([regex]::Matches($t, '\\p')).Count
    $ms += 160 * ($t.Length - 2 * $nl - 2 * $np) + 800 * $nl + 1000 * $np }
  Start-Sleep -Milliseconds ($ms + 500)
}
if ($Wait -gt 0) { Write-Host "--- waiting $Wait s"; Start-Sleep -Seconds $Wait }

Write-Host '--- the picture'
[void](On 'rm -f /tmp/nexplay-shot.ppm'); Cmd 'shot /tmp/nexplay-shot.ppm'
$ok = $false
for ($i = 0; $i -lt 10 -and -not $ok; $i++) { Start-Sleep -Milliseconds 700; $ok = (On 'test -s /tmp/nexplay-shot.ppm && echo yes; true').Trim() -eq 'yes' }
if ($ok) {
  New-Item -ItemType Directory -Force (Split-Path $Shot) | Out-Null
  if ($Port) { & $sh -Port $Port -Timeout 60 -Get /tmp/nexplay-shot.ppm $Shot } else { & $sh -Timeout 60 -Get /tmp/nexplay-shot.ppm $Shot }
  & node tools/ppm2png.mjs $Shot
  Write-Host "  $([IO.Path]::ChangeExtension($Shot, '.png'))"
} else { Write-Host '  (no picture: is nexplay running, and new enough to take commands?)' }

Write-Host '--- the log since then'
On 'awk "/--- remote run/ { f = 1 } f" /tmp/pcu/nexplay-log.txt | grep -E "^playing|^speed: [0-9]|^remote|isn.t|ROM|^config|^Pi:|ended" | tail -12; true' 60
