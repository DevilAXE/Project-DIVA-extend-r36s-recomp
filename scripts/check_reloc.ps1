# Comprueba que la reubicación del EBOOT en C (launcher --reloc) da los mismos bytes que
# scripts/prxreloc.py, la versión de referencia. Si alguien cambia una de las dos, el juego
# compila igual pero se cuelga al arrancar: esta prueba lo dice antes.
# Usa tu EBOOT descifrado, así que solo corre en tu equipo.
#   powershell -ExecutionPolicy Bypass -File scripts\check_reloc.ps1
$R   = Split-Path -Parent $PSScriptRoot
$In  = "$R\game\jp\PSP_GAME\SYSDIR\NPJH50465_EBOOT.BIN"
$Out = "$R\build\check_reloc"
New-Item -ItemType Directory -Force $Out | Out-Null
$p = Start-Process -FilePath "$R\build\game\diva_launcher.exe" -ArgumentList "--reloc", "`"$In`"", "`"$Out\c.elf`"" -Wait -PassThru
if ($p.ExitCode -ne 0) { "ERROR: launcher --reloc falló (código $($p.ExitCode))"; exit 1 }
python "$R\scripts\prxreloc.py" $In "$Out\py.elf" | Out-Null
if ($LASTEXITCODE -ne 0) { "ERROR: prxreloc.py falló"; exit 1 }
$c  = (Get-FileHash "$Out\c.elf" -Algorithm SHA1).Hash
$py = (Get-FileHash "$Out\py.elf" -Algorithm SHA1).Hash
if ($c -ne $py) { "ERROR: la reubicación en C ($c) no coincide con la de Python ($py)"; exit 1 }
"OK: las dos reubicaciones coinciden ($c)"
