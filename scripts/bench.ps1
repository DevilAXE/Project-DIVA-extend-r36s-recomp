# Prueba de rendimiento repetible: partida nueva (en build\bench, sin tocar tus
# partidas) → menú → «ねこみみスイッチ» NORMAL. Mide los FPS y la CPU por hilo
# durante la canción (de 150 a 162 s).
#
#   powershell -ExecutionPolicy Bypass -File scripts\bench.ps1 [-NoBuild] [-Exe build\game-prof\diva_extend.exe]
#       [-Renderer gl|software] [-Scale 1..8] [-Tag nombre] [-Shots]
#
# Resultado: build\bench\<tag>.txt (y un resumen en pantalla).
# -Shots guarda una captura cada 5 s en build\bench\data (para comparar la imagen).
param([switch]$NoBuild, [string]$Exe = "", [string]$Renderer = "", [int]$Scale = 0, [string]$Tag = "bench", [switch]$Shots, [string]$Affinity = "")

$R  = Split-Path -Parent $PSScriptRoot
$env:PATH = "$env:LOCALAPPDATA\DivaExtendRecomp\toolchain\Scripts;$env:PATH"
if (-not $Exe) { $Exe = "$R\build\game\diva_extend.exe" }
if (-not $NoBuild) {
    cmake --build (Split-Path -Parent $Exe) --target diva_extend 2>&1 | Select-String " error" | Select-Object -First 5
}
$D = "$R\build\bench"
New-Item -ItemType Directory -Force $D | Out-Null
$T = "$D\data"
if (Test-Path $T) { Remove-Item -Recurse -Force $T }
New-Item -ItemType Directory $T | Out-Null
Copy-Item "$R\game\data\settings.ini" $T

$env:DIVAEX_MUTE = "1"
if ($Shots) { Remove-Item env:DIVAEX_NOSHOT -ErrorAction SilentlyContinue } else { $env:DIVAEX_NOSHOT = "1" }
$env:DIVAEX_CPU_FROM = "150000"
$env:DIVAEX_AUTO = "circle,none,none,start,up,circle,none,none" + (",circle,none" * 50)
if ($Renderer) { $env:DIVAEX_RENDERER = $Renderer } else { Remove-Item env:DIVAEX_RENDERER -ErrorAction SilentlyContinue }
if ($Scale) { $env:DIVAEX_SCALE = "$Scale" } else { Remove-Item env:DIVAEX_SCALE -ErrorAction SilentlyContinue }
$log = "$D\$Tag.txt"
$p = Start-Process -FilePath $Exe -WorkingDirectory (Split-Path -Parent $Exe) `
    -ArgumentList "`"$R\game\jp\PSP_GAME\SYSDIR\NPJH50465_EBOOT.reloc.elf`"", "`"$R\game\jp`"", "`"$T`"", "162" `
    -RedirectStandardError $log -RedirectStandardOutput "$D\out.txt" -PassThru -NoNewWindow
# -Affinity 0x300: solo esos procesadores lógicos (p. ej. 2 núcleos de eficiencia), para simular un equipo modesto.
if ($Affinity) { $p.ProcessorAffinity = [IntPtr][Convert]::ToInt64($Affinity, 16) }
$peak = 0
$clock = [Diagnostics.Stopwatch]::StartNew()
while (-not $p.HasExited) {
    try { $p.Refresh(); if ($p.PeakWorkingSet64 -gt $peak) { $peak = $p.PeakWorkingSet64 } } catch {}
    Start-Sleep -Milliseconds 2000
    if ($clock.Elapsed.TotalSeconds -gt 260) { $p.Kill(); "matado por tiempo" }
}
"RAM máxima: {0:N0} MB" -f ($peak / 1MB)
"DIVAEX_MUTE", "DIVAEX_NOSHOT", "DIVAEX_CPU_FROM", "DIVAEX_AUTO", "DIVAEX_RENDERER", "DIVAEX_SCALE" |
    ForEach-Object { Remove-Item "env:$_" -ErrorAction SilentlyContinue }

# FPS durante la canción: flips entre las líneas [host] de 150 s y 160 s.
$h = Select-String $log -Pattern '^\[host\] (\d+)s .* flips (\d+)' | ForEach-Object {
    [pscustomobject]@{ s = [int]$_.Matches[0].Groups[1].Value; f = [int]$_.Matches[0].Groups[2].Value } }
$a = $h | Where-Object { $_.s -ge 150 } | Select-Object -First 1
$b = $h | Where-Object { $_.s -ge 160 } | Select-Object -First 1
if ($a -and $b -and $b.s -gt $a.s) { "FPS en la canción: {0:N1}" -f (($b.f - $a.f) / ($b.s - $a.s)) } else { "FPS: sin datos" }
Select-String $log -Pattern '^\[cpu\]' | ForEach-Object Line
Select-String $log -Pattern 'excep|crash|invalid' | Select-Object -First 3 | ForEach-Object Line
