param([string]$Path = 'build/m1.dll')
$ErrorActionPreference = 'Stop'
if ([Environment]::Is64BitProcess) {
    & "$env:windir\SysWOW64\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath $Path
    exit $LASTEXITCODE
}
$dll = (Resolve-Path "$PSScriptRoot\$Path").Path
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M1Check {
    [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern IntPtr LoadLibrary(string path);
    [DllImport("kernel32", ExactSpelling=true)]
    public static extern IntPtr GetProcAddress(IntPtr module, string name);
    [DllImport(@"$dll", CallingConvention=CallingConvention.Cdecl)]
    public static extern IntPtr m1snd_get_info_str(int type, int index);
}
"@
$module = [M1Check]::LoadLibrary($dll)
if (!$module.ToInt32()) { throw "LoadLibrary failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())" }
$names = Select-String -Path "$PSScriptRoot\m1ui.h" -Pattern '^DLLEXPORT .*?(m1snd_\w+)\(' | ForEach-Object { $_.Matches[0].Groups[1].Value }
if (!$names) { throw 'No API declarations found' }
foreach ($name in $names) {
    if ([M1Check]::GetProcAddress($module,$name) -eq [IntPtr]::Zero) { throw "Missing $name" }
}
$version = [Runtime.InteropServices.Marshal]::PtrToStringAnsi([M1Check]::m1snd_get_info_str(3,0))
if ($version -ne '0.7.9a1') { throw "Unexpected version $version" }
"Win32 M1 $version, $($names.Count) exports OK"
