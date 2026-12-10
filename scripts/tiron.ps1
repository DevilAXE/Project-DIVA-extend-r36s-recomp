# Provoca un tirón: congela el proceso del juego unos milisegundos (como un parón de Windows).
#   powershell -ExecutionPolicy Bypass -File scripts\tiron.ps1 [-Ms 400]
# Sirve para comprobar que el audio recupera el ritmo tras un tirón durante una canción.
param([int]$Ms = 400)
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Tiron {
    [DllImport("ntdll.dll")] public static extern int NtSuspendProcess(IntPtr h);
    [DllImport("ntdll.dll")] public static extern int NtResumeProcess(IntPtr h);
}
"@
$p = Get-Process diva_extend -ErrorAction Stop | Select-Object -First 1
[Tiron]::NtSuspendProcess($p.Handle) | Out-Null
Start-Sleep -Milliseconds $Ms
[Tiron]::NtResumeProcess($p.Handle) | Out-Null
"tirón de $Ms ms en el proceso $($p.Id)"
