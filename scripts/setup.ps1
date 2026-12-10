# Deja un clon nuevo listo para compilar: descarga psprecomp (fork diva-recomp de Rhalekey) en el
# commit probado, le aplica nuestros parches (patches\) y compila el launcher y allegrexrecomp.
#
#   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
#
# Requisitos: git y Python 3 en el PATH. Después: Launcher.bat → elige tu ISO → Preparar juego.
$ErrorActionPreference = "Stop"
$R = Split-Path -Parent $PSScriptRoot
$P = "$R\refs\Rhalekey_psprecomp-diva"
$Base = "4dd4242"   # origin/diva-recomp sobre el que están hechos los parches

if (-not (Test-Path "$P\CMakeLists.txt")) {
    Write-Output "Descargando psprecomp..."
    git clone -q https://github.com/Rhalekey/psprecomp.git $P
    if ($LASTEXITCODE -ne 0) { Write-Output "ERROR: no se pudo clonar psprecomp"; exit 1 }
    git -C $P checkout -q -b divaextend $Base
    $patches = (Get-ChildItem "$R\patches\*.patch" | Sort-Object Name).FullName
    # Identidad solo para estos commits locales: no hace falta tener git configurado.
    git -C $P -c user.name=DivaExtendRecomp -c user.email=setup@localhost am -q $patches
    if ($LASTEXITCODE -ne 0) { git -C $P am --abort; Write-Output "ERROR: los parches no se aplicaron"; exit 1 }
    Write-Output "psprecomp listo ($($patches.Count) parches aplicados)."
}

& "$PSScriptRoot\build.ps1"
exit $LASTEXITCODE
