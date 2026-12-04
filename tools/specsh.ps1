# A command on TheSpectrum, from this PC, over USB (the console's side: console/usb-serial.sh): a USB-A to USB-A
# cable from the PC to the console's main-board USB-A socket (the OTG port, which the script makes a device), the
# console powered from its USB-C socket as ever.
#   & tools/specsh.ps1 'uname -a'                          prints what it printed; exits with its status
#   & tools/specsh.ps1 -Put build/arm/nexplay /tmp/pcu/Modes/ZEsarUX_Mode/nexplay/nexplay
#                                                               a file across (base64), checked by its MD5
#   & tools/specsh.ps1 -Get /tmp/nexplay-shot.ppm build/shot.ppm      and one back
# The port: -Port, or the first USB serial port that isn't Bluetooth. A command's output ends at a marker it echoes;
# one that takes long gets -Timeout seconds (default 20).
param([Parameter(Position = 0)][string]$Command = '', [string]$Port = '', [int]$Timeout = 20,
      [string]$Put = '', [string]$Get = '', [Parameter(Position = 1)][string]$To = '')
$ErrorActionPreference = 'Stop'
if (-not $Port) {
  $p = Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\((COM\d+)\)' -and $_.PNPDeviceID -like 'USB\*' } | Select-Object -First 1
  if (-not $p) { throw "no USB serial port: is the A-to-A cable in, and nexplay's mode started with usb-serial on the key?" }
  $Port = [regex]::Match($p.Name, 'COM\d+').Value
}
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.ReadTimeout = 500; $sp.WriteTimeout = 10000; $sp.NewLine = "`n"; $sp.DtrEnable = $true; $sp.RtsEnable = $true
$sp.Open()
function Run([string]$cmd, [int]$secs) {
  $sp.DiscardInBuffer()
  $mark = "__done_" + [guid]::NewGuid().ToString('N').Substring(0, 8)
  $sp.Write("{ $cmd`n} </dev/null`necho $mark `$?`n")   # (no input: the shell's own is the cable, and a command that read it would never end)
  $out = New-Object System.Text.StringBuilder
  $until = (Get-Date).AddSeconds($secs)
  while ((Get-Date) -lt $until) {
    try { $line = $sp.ReadLine() } catch [TimeoutException] { continue }
    $line = $line.TrimEnd("`r")
    if ($line.StartsWith($mark)) { return @($out.ToString(), [int]($line.Substring($mark.Length).Trim())) }
    if ($line -match "echo $mark") { continue }                 # (an interactive shell's echo of it)
    [void]$out.AppendLine($line)
  }
  throw "no answer within $secs s:`n$($out.ToString())"
}
try {
  if ($Put) {
    if (-not $To) { $To = $Command }
    if (-not $To) { throw "-Put file needs where to: -Put local remote" }
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path $Put))
    $md5 = ([BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash($bytes)) -replace '-', '').ToLower()
    $b64 = [Convert]::ToBase64String($bytes)
    $tmp = "$To.part"
    [void](Run "rm -f '$tmp'" 10)
    $chunk = 16000                                                # (a line a chunk: the shell reads through a pipe, so any length)
    for ($i = 0; $i -lt $b64.Length; $i += $chunk) {
      $s = $b64.Substring($i, [Math]::Min($chunk, $b64.Length - $i))
      $r = Run "echo '$s' >> '$tmp'" 20
      if ($r[1] -ne 0) { throw "writing $tmp failed: $($r[0])" }
      Write-Progress -Activity "to TheSpectrum: $To" -PercentComplete ([int](100 * $i / $b64.Length))
    }
    $r = Run "base64 -d '$tmp' > '$To.new' && rm -f '$tmp' && md5sum '$To.new'" 60
    if ($r[0] -notmatch $md5) { throw "MD5 doesn't match (sent $md5): $($r[0])" }
    $r = Run "mv -f '$To.new' '$To' && sync && ls -l '$To'" 30
    Write-Output "sent $Put -> $To ($($bytes.Length) bytes, md5 $md5)"; Write-Output $r[0].Trim()
    exit 0
  }
  if ($Get) {
    if (-not $To) { $To = $Command }
    if (-not $To) { throw "-Get file needs where to: -Get remote local" }
    $m = Run "md5sum '$Get'" 30
    if ($m[1] -ne 0) { throw "can't read $Get on the console: $($m[0])" }
    $want = ($m[0].Trim() -split '\s+')[0]
    $r = Run "base64 '$Get'" ([Math]::Max($Timeout, 60))
    $bytes = [Convert]::FromBase64String(($r[0] -replace '\s', ''))
    $got = ([BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash($bytes)) -replace '-', '').ToLower()
    if ($got -ne $want) { throw "MD5 doesn't match (console $want, here $got)" }
    $full = if ([IO.Path]::IsPathRooted($To)) { $To } else { [IO.Path]::GetFullPath((Join-Path (Get-Location) $To)) }
    [IO.File]::WriteAllBytes($full, $bytes)
    Write-Output "got $Get -> $To ($($bytes.Length) bytes, md5 $got)"
    exit 0
  }
  $r = Run $Command $Timeout
  Write-Output $r[0].TrimEnd(); exit $r[1]
} finally { $sp.Close() }
