# Arma el paquete para otros PC: build\package\DivaExtendRecomp\ y build\package\DivaExtendRecomp-<versión>.zip
#
#   powershell -ExecutionPolicy Bypass -File scripts\package.ps1 [-Version 0.1]
#
# Lleva el launcher, allegrexrecomp, xdelta3, el runtime ya compilado (sdk\lib), los objetos del
# host (sdk\host) y la lista de hooks. No lleva nada del juego, ni claves, ni código GPL: pspdecrypt
# y Zig los descarga el launcher al preparar el juego (ver scripts\paquete\AVISOS.txt).
param([string]$Version = "0.1")
$ErrorActionPreference = "Stop"
$R = Split-Path -Parent $PSScriptRoot
$env:PATH = "$env:LOCALAPPDATA\DivaExtendRecomp\toolchain\Scripts;$env:PATH"

cmake --build "$R\build\game" --target diva_extend diva_launcher allegrexrecomp | Select-String " error"
if ($LASTEXITCODE -ne 0) { "ERROR: la compilación falló"; exit 1 }

$P = "$R\build\package\DivaExtendRecomp"
if (Test-Path $P) { Remove-Item -Recurse -Force $P }
New-Item -ItemType Directory "$P\bin", "$P\sdk\include", "$P\sdk\lib", "$P\sdk\host", "$P\licencias" | Out-Null

Copy-Item "$R\build\game\diva_launcher.exe" "$P\DivaExtendRecomp.exe"
Copy-Item "$R\build\game\psprecomp\tools\allegrexrecomp\allegrexrecomp.exe" "$P\bin\"
Copy-Item (Get-ChildItem "$R\tools\xdelta3" -Recurse -Filter xdelta3.exe | Select-Object -First 1).FullName "$P\bin\"
Copy-Item -Recurse "$R\refs\Rhalekey_psprecomp-diva\include\psprecomp" "$P\sdk\include\"
Copy-Item "$R\build\game\psprecomp\libpsprecomp.a" "$P\sdk\lib\"
Get-ChildItem "$R\build\game\CMakeFiles\diva_extend.dir\src\host\*.obj" | Copy-Item -Destination "$P\sdk\host\"
Copy-Item "$R\build\game\icono.res" "$P\sdk\host\"
Copy-Item "$R\src\host\hooks.txt" "$P\sdk\"
Copy-Item -Recurse "$R\lang" "$P\lang"   # traducciones propias: solo «dirección = texto», sin texto del juego
Copy-Item -Recurse "$R\fonts" "$P\fonts" # M PLUS Rounded 1c (OFL) para las imágenes traducidas
Copy-Item "$R\scripts\paquete\LEEME.txt", "$R\scripts\paquete\README.txt", "$R\scripts\paquete\AVISOS.txt" $P
Copy-Item "$R\LICENSE" "$P\LICENSE.txt"
Copy-Item "$R\docs\licencias\*" "$P\licencias\"

# Zig deja en cada objeto la ruta de su carpeta temporal (C:/Users/<usuario>/AppData/...), aunque se
# compile sin depuración: se tapa el usuario con «x» del mismo largo (COFF no lleva suma de control y
# en el .a no se mueve ningún desplazamiento).
$user = [Text.Encoding]::ASCII.GetBytes($env:USERNAME)
foreach ($f in Get-ChildItem "$P\sdk" -Recurse -Include *.obj, *.a) {
    $b = [IO.File]::ReadAllBytes($f.FullName)
    for ($i = 0; $i -le $b.Length - $user.Length; $i++) {
        $j = 0; while ($j -lt $user.Length -and $b[$i + $j] -eq $user[$j]) { $j++ }
        if ($j -eq $user.Length) { for ($k = 0; $k -lt $j; $k++) { $b[$i + $k] = 0x78 } }
    }
    [IO.File]::WriteAllBytes($f.FullName, $b)
}
$leak = Get-ChildItem $P -Recurse -File | Where-Object { [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($_.FullName)).Contains($env:USERNAME) }
if ($leak) { "ERROR: el paquete lleva el nombre de usuario:"; $leak.FullName; exit 1 }

# Comprobación: que no se cuele nada del juego (EBOOT, CPK, ISO, C generado, claves).
$bad = Get-ChildItem $P -Recurse -File | Where-Object { $_.Extension -match '^\.(iso|cpk|edat|elf|pmf|xdelta)$' -or $_.Name -match '^divaex_' -or $_.Name -match 'EBOOT' }
if ($bad) { "ERROR: el paquete lleva archivos que no debe:"; $bad.FullName; exit 1 }

$zip = "$R\build\package\DivaExtendRecomp-$Version.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $P -DestinationPath $zip
$size = (Get-Item $zip).Length / 1MB
"Paquete: $zip ({0:N1} MB)" -f $size
