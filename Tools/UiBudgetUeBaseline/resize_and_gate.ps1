param([string]$ProjectDir)
# Resizes the UE editor main window so its client area is 1920x1080, then writes the gate file.
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class BudgetWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
"@
$process = Get-Process UnrealEditor | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
if ($null -eq $process) { Write-Error "no editor window"; exit 1 }
$handle = $process.MainWindowHandle
if ($handle -eq [IntPtr]::Zero) { Write-Error "no main window"; exit 1 }
[BudgetWin]::ShowWindow($handle, 9) | Out-Null
Start-Sleep -Milliseconds 500
for ($attempt = 0; $attempt -lt 5; $attempt++) {
    $window = New-Object BudgetWin+RECT
    $client = New-Object BudgetWin+RECT
    [BudgetWin]::GetWindowRect($handle, [ref]$window) | Out-Null
    [BudgetWin]::GetClientRect($handle, [ref]$client) | Out-Null
    $clientWidth = $client.Right - $client.Left
    $clientHeight = $client.Bottom - $client.Top
    if ($clientWidth -eq 1920 -and $clientHeight -eq 1080) { break }
    $width = ($window.Right - $window.Left) - $clientWidth + 1920
    $height = ($window.Bottom - $window.Top) - $clientHeight + 1080
    [BudgetWin]::SetWindowPos($handle, [IntPtr]::Zero, 40, 40, $width, $height, 0x0040) | Out-Null
    Start-Sleep -Milliseconds 500
}
[BudgetWin]::SetForegroundWindow($handle) | Out-Null
Write-Output "client ${clientWidth}x${clientHeight}"
if ($clientWidth -ne 1920 -or $clientHeight -ne 1080) { Write-Error "client size mismatch"; exit 1 }
Set-Content -Path (Join-Path $ProjectDir "measure.gate") -Value "go"
