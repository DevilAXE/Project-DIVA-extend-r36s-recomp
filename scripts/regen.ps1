# Regenera el C del juego desde el EBOOT reubicado, con los hooks del host.
#
#   powershell -ExecutionPolicy Bypass -File scripts\regen.ps1
#
# Los hooks (src\host\hooks.txt) llaman a psp_game_hook(addr) en src\host\main.c al pasar por esa dirección.
$R  = Split-Path -Parent $PSScriptRoot
$E  = "$R\game\jp\PSP_GAME\SYSDIR\NPJH50465_EBOOT.reloc.elf"
$X  = "$R\build\game\psprecomp\tools\allegrexrecomp\allegrexrecomp.exe"   # lo compila scripts\build.ps1
if (-not (Test-Path $X)) { Write-Output "ERROR: falta allegrexrecomp; ejecuta antes scripts\build.ps1"; exit 1 }
$Hooks = Get-Content "$R\src\host\hooks.txt" | ForEach-Object { ($_ -split "#")[0].Trim() } | Where-Object { $_ }
New-Item -ItemType Directory -Force "$R\build\generated" | Out-Null   # allegrexrecomp no la crea
& $X emit $E "$R\build\generated" divaex ($Hooks | ForEach-Object { "--hook"; $_ }) 2>&1 | Select-String "files changed|error" | ForEach-Object Line
exit $LASTEXITCODE
