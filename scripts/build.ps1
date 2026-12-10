# Compila el port (build\game\diva_extend.exe) con el toolchain local (Zig + CMake + Ninja).
#   powershell -ExecutionPolicy Bypass -File scripts\build.ps1
# Si el toolchain no existe, lo instala una vez en %LOCALAPPDATA%\DivaExtendRecomp\toolchain.
$R  = Split-Path -Parent $PSScriptRoot
$Tc = Join-Path $env:LOCALAPPDATA "DivaExtendRecomp\toolchain"
$Py = Join-Path $Tc "Scripts\python.exe"
if (-not (Test-Path (Join-Path $Tc "Scripts\zcc.cmd"))) {
    Write-Output "Instalando el compilador (una sola vez)..."
    python -m venv $Tc
    & $Py -m pip install -q cmake ninja ziglang
    foreach ($p in @(@("cc","zcc"),@("ar","zar"),@("ranlib","zranlib"))) {
        "@`"$Py`" -m ziglang $($p[0]) %*" | Set-Content -Encoding ascii (Join-Path $Tc "Scripts\$($p[1]).cmd")
    }
}
$env:PATH = "$Tc\Scripts;$env:PATH"
$B = "$R\build\game"
if (-not (Test-Path "$B\build.ninja")) {
    cmake -S $R -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_COMPILER=$Tc\Scripts\zcc.cmd" "-DCMAKE_AR=$Tc\Scripts\zar.cmd" "-DCMAKE_RANLIB=$Tc\Scripts\zranlib.cmd"
}
Write-Output "Compilando (puede tardar varios minutos la primera vez)..."
# Sin C generado todavía solo hay herramientas (launcher, allegrexrecomp); con él, el juego.
# No se recompila el launcher aquí: lo llama el propio launcher y su .exe está en uso.
if (Get-ChildItem "$R\build\generated\*.c" -ErrorAction SilentlyContinue) {
    cmake --build $B --target diva_extend
    $out = "build\game\diva_extend.exe"
} else {
    cmake --build $B --target diva_launcher allegrexrecomp
    $out = "build\game\diva_launcher.exe (abre Launcher.bat y elige tu ISO)"
}
if ($LASTEXITCODE -ne 0) { Write-Output "ERROR: la compilación falló"; exit 1 }
Write-Output "Compilación terminada: $out"
