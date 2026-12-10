# Prueba de resistencia: partida nueva en build\bench\soak y ○ cada 3 s durante N
# segundos. Tras la primera canción, ○ en resultados es «RETRY», así que repite
# canción → resultados → canción. Anota cada 30 s la RAM y los FPS, para ver fugas
# de memoria, caídas de ritmo o cuelgues.
#
#   powershell -ExecutionPolicy Bypass -File scripts\soak.ps1 [-Seconds 900] [-Exe ...]
param([int]$Seconds = 900, [string]$Exe = "", [switch]$Shots)

$R = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = "$R\build\game\diva_extend.exe" }
$D = "$R\build\bench\soak"
if (Test-Path $D) { Remove-Item -Recurse -Force $D }
New-Item -ItemType Directory $D | Out-Null
Copy-Item "$R\game\data\settings.ini" $D

$env:DIVAEX_MUTE = "1"
if ($Shots) { Remove-Item env:DIVAEX_NOSHOT -ErrorAction SilentlyContinue } else { $env:DIVAEX_NOSHOT = "1" }
$env:DIVAEX_AUTO = "circle,none,none,start,up,circle,none,none" + (",circle,none" * 400)
$log = "$R\build\bench\soak.txt"
$p = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path -Parent $Exe) `
    -ArgumentList "`"$R\game\jp\PSP_GAME\SYSDIR\NPJH50465_EBOOT.reloc.elf`"", "`"$R\game\jp`"", "`"$D`"", "$Seconds" `
    -RedirectStandardError $log -RedirectStandardOutput "$R\build\bench\soak_out.txt" -PassThru -NoNewWindow
$clock = [Diagnostics.Stopwatch]::StartNew()
$rows = @()
while (-not $p.HasExited) {
    Start-Sleep -Seconds 30
    try { $p.Refresh(); $rows += "{0,5:N0} s  RAM {1,5:N0} MB  CPU acumulada {2,6:N1} s" -f $clock.Elapsed.TotalSeconds, ($p.WorkingSet64 / 1MB), $p.TotalProcessorTime.TotalSeconds } catch {}
    if ($clock.Elapsed.TotalSeconds -gt $Seconds + 90) { $p.Kill(); $rows += "matado por tiempo" }
}
"DIVAEX_MUTE", "DIVAEX_NOSHOT", "DIVAEX_AUTO" | ForEach-Object { Remove-Item "env:$_" -ErrorAction SilentlyContinue }
$rows
"código de salida: $($p.ExitCode)"
# FPS por tramos de 60 s
$h = Select-String $log -Pattern '^\[host\] (\d+)s .* flips (\d+)' | ForEach-Object {
    [pscustomobject]@{ s = [int]$_.Matches[0].Groups[1].Value; f = [int]$_.Matches[0].Groups[2].Value } }
$prev = $null
foreach ($x in $h) { if ($x.s % 60 -eq 0) { if ($prev) { "{0,4} s: {1:N1} FPS" -f $x.s, (($x.f - $prev.f) / ($x.s - $prev.s)) }; $prev = $x } }
Select-String $log -Pattern 'excep|crash|invalid|unimplemented' | Select-Object -First 5 | ForEach-Object Line
