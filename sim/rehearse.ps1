# Dress rehearsal of the whole rover system on this PC. See docs/dress-rehearsal.md.
#
#   .\rehearse.ps1              runs A, B and C side by side (about 55 minutes)
#   .\rehearse.ps1 -Runs C      just one of them
#   .\rehearse.ps1 -Quick       a 60 m x 40 m pitch, faster, for checking the set-up works
#   -Minutes 5                  give up after this long (default 75 minutes, 40 with -Quick)
#
# A uses the real RTK2go caster (one connection for the whole run) and needs the email in
# sim\ntrip.env or $env:RTK2GO_EMAIL. B and C use the fake caster. Results, logs and
# screenshots go to sim\logs\rehearsal\<run>.
param([string]$Runs = "A,B,C", [switch]$Quick, [double]$Minutes = 0)
$ErrorActionPreference = "Stop"
$sim = $PSScriptRoot
$fw = Join-Path $sim "..\firmware"

# 1. The firmware core for the PC, with the phone page built in (needs CMake, Ninja, MSYS2 UCRT64 g++)
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
cmake -S "$fw\host" -B "$fw\host\build" -G Ninja -DCMAKE_CXX_COMPILER=g++ | Out-Null
cmake --build "$fw\host\build"
if ($LASTEXITCODE) { throw "firmware host build failed" }

# 2. Python with the simulator and Playwright (it drives the Chrome already on the PC)
$py = Join-Path $sim ".venv\Scripts\python.exe"
if (-not (Test-Path $py)) { python -m venv (Join-Path $sim ".venv") }
& $py -m pip install -q -r (Join-Path $sim "requirements.txt") -r (Join-Path $sim "requirements-rehearsal.txt")

# 3. The runs, side by side
$all = @{
  A = @("--name", "A: RTK2go Dclt, two-peg setup", "--caster", "rtk2go", "--mount", "Dclt", "--setup", "pegs")
  B = @("--name", "B: fake caster, placed on map grid", "--caster", "fake", "--setup", "place")
  C = @("--name", "C: fake caster, five faults", "--caster", "fake", "--setup", "pegs", "--faults", "all")
}
$procs = @()
foreach ($r in $Runs.Split(",")) {
  $r = $r.Trim()
  $out = Join-Path $sim "logs\rehearsal\$r"
  New-Item -ItemType Directory -Force $out | Out-Null
  $a = @("-m", "pmsim", "rehearse") + $all[$r] + @("--out", $out)
  if ($Quick) { $a += @("--size", "60,40,5", "--minutes", "40") }
  if ($Minutes -gt 0) { $a += @("--minutes", "$Minutes") }
  $a = $a | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }   # Start-Process does not quote
  Write-Host "Starting run $r (log: $out\run.log)"
  $procs += Start-Process -FilePath $py -ArgumentList $a -WorkingDirectory $sim -NoNewWindow -PassThru `
    -RedirectStandardOutput "$out\run.log" -RedirectStandardError "$out\run.err"
}
$procs | Wait-Process
foreach ($r in $Runs.Split(",")) {
  Write-Host "`n== Run $($r.Trim())"
  Get-Content (Join-Path $sim "logs\rehearsal\$($r.Trim())\table.md") | Select-Object -Last 3
}
