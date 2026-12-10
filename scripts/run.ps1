# Compila y ejecuta el port durante N segundos, y convierte las capturas a PNG.
#
#   powershell -ExecutionPolicy Bypass -File scripts\run.ps1 [-Seconds 40] [-Auto] [-NoBuild]
#
# -Auto pulsa ○ cada 3 s desde el segundo 20 (DIVAEX_AUTO=1).
# -Keys "up,circle,..." pulsa esa secuencia, un botón cada 3 s desde el segundo 20.
# Sin -Sound, el audio corre a volumen cero (DIVAEX_MUTE=1).
# Log: build\game\run.txt. Capturas: game\data\frame_NNNs.png (fuera de git).
param([int]$Seconds = 40, [switch]$Auto, [string]$Keys = "", [switch]$NoBuild, [switch]$Sound)

$R  = Split-Path -Parent $PSScriptRoot
$Tc = Join-Path $env:LOCALAPPDATA "DivaExtendRecomp\toolchain"
$env:PATH = "$Tc\Scripts;$env:PATH"
$E  = "$R\game\jp\PSP_GAME\SYSDIR\NPJH50465_EBOOT.reloc.elf"

if (-not $NoBuild) {
    cmake --build "$R\build\game" --target diva_extend -- -k 0 *> "$R\build\game\build.log"
    if ($LASTEXITCODE -ne 0) {
        Select-String -Path "$R\build\game\build.log" -Pattern "error:" | Select-Object -First 5 | ForEach-Object Line
        exit 1
    }
}
Remove-Item "$R\game\data\frame_*" -ErrorAction SilentlyContinue
$env:DIVAEX_MUTE = if ($Sound) { "0" } else { "1" }
$env:DIVAEX_AUTO = if ($Keys) { $Keys } elseif ($Auto) { "1" } else { "0" }
$p = Start-Process -FilePath "$R\build\game\diva_extend.exe" -WorkingDirectory "$R\build\game" `
    -ArgumentList "`"$E`"", "`"$R\game\jp`"", "`"$R\game\data`"", "$Seconds" `
    -RedirectStandardError "$R\build\game\run.txt" -RedirectStandardOutput "$R\build\game\run_out.txt" -PassThru -NoNewWindow
if (-not $p.WaitForExit(($Seconds + 30) * 1000)) { $p.Kill(); "matado por timeout" }
Get-Content "$R\build\game\run.txt" | Select-String "\[host\]|unimplemented firmware|bad |excep|created" |
    Select-Object -Last 30 | ForEach-Object Line
$ppm = Get-ChildItem "$R\game\data\frame_*.ppm" -ErrorAction SilentlyContinue | ForEach-Object FullName
if ($ppm) { python "$R\scripts\ppm2png.py" $ppm | Out-Null; Remove-Item $ppm }
