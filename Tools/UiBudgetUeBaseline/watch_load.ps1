param([string]$ProjectDir, [double]$ControlSeconds = 0)
# Records the CPU load of processes other than the UE editor from the gate file until measure.done
# (Rocks UiToolkit 50.6 UB3c: (delta busy - delta editor - delta interrupt/DPC) / delta total, average and
# 250 ms interval peak). Interrupt and DPC time are read directly (NtQuerySystemInformation
# SystemProcessorPerformanceInformation) instead of being inferred, so short-lived processes still count.
# -ControlSeconds N runs a control window of N seconds without the editor (writes ue_load_control.txt).
# 보수적으로 센다: 이 도구 자신(PowerShell)과 UE가 띄운 다른 이름의 프로세스(ShaderCompileWorker 등)는
# 다른 프로세스이고, 측정 중 끝난 UnrealEditor 프로세스의 시간도 빠진다. 빼는 인터럽트·DPC에는 다른
# 프로세스가 일으킨 것(빌드의 디스크 I/O 등)도 들어 있다 — 대조 창의 몫으로 크기를 본다.
# 끝 표시 뒤 한 번 더 읽어 짧은 끝 구간은 평균에만 넣는다(Rocks BudgetCpuLoadWatch와 같다).
# 구간 최대에는 잰 길이가 250 ms를 채운 구간만 넣는다 — Sleep은 timer 틱 단위로 일찍 깰 수 있다.
# 대조 창은 UnrealEditor가 떠 있으면 거절한다(앞 실행이 닫히는 중이면 그 몫이 빠진 값이 된다).
# 측정 중 에디터가 끝 표시 전에 끝나면 판정을 ABORTED로 적고 exit 1로 끝난다.
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class BudgetCpu {
    [DllImport("kernel32.dll")] public static extern bool GetSystemTimes(out long idle, out long kernel, out long user);
    [DllImport("ntdll.dll")] public static extern int NtQuerySystemInformation(int infoClass, IntPtr info, int length, out int returned);
    const int ProcessorPerformanceClass = 8;
    const int EntryBytes = 48;
    const int DpcOffset = 24;
    const int InterruptOffset = 32;
    public static long InterruptAndDpc() {
        int count = Environment.ProcessorCount;
        int length = EntryBytes * count;
        IntPtr buffer = Marshal.AllocHGlobal(length);
        try {
            int returned;
            int status = NtQuerySystemInformation(ProcessorPerformanceClass, buffer, length, out returned);
            if (status != 0) { throw new InvalidOperationException("NtQuerySystemInformation failed: " + status); }
            long sum = 0;
            for (int i = 0; i < returned / EntryBytes; ++i) {
                sum += Marshal.ReadInt64(buffer, i * EntryBytes + DpcOffset);
                sum += Marshal.ReadInt64(buffer, i * EntryBytes + InterruptOffset);
            }
            return sum;
        } finally {
            Marshal.FreeHGlobal(buffer);
        }
    }
}
"@
if ([string]::IsNullOrEmpty($ProjectDir)) { Write-Error "usage: watch_load.ps1 -ProjectDir <work dir> [-ControlSeconds N]"; exit 2 }
New-Item -ItemType Directory -Force -Path $ProjectDir | Out-Null
$limit = 0.10
$intervalMilliseconds = 250
$doneFile = Join-Path $ProjectDir "measure.done"
$outFile = Join-Path $ProjectDir ($(if ($ControlSeconds -gt 0) { "ue_load_control.txt" } else { "ue_load.txt" }))

function Read-Times {
    $idle = 0L; $kernel = 0L; $user = 0L
    if (-not [BudgetCpu]::GetSystemTimes([ref]$idle, [ref]$kernel, [ref]$user)) { throw "GetSystemTimes failed" }
    $own = 0L
    $editors = 0
    foreach ($process in Get-Process UnrealEditor -ErrorAction SilentlyContinue) { $own += $process.TotalProcessorTime.Ticks; $editors++ }
    if ($ControlSeconds -gt 0 -and $editors -gt 0) { Write-Error "control window needs no UnrealEditor process ($editors running)"; exit 1 }

    [pscustomobject]@{ Busy = $kernel - $idle + $user; Total = $kernel + $user; Own = $own; Isr = [BudgetCpu]::InterruptAndDpc() }
}

# 0-1 shares of the interval: other (with interrupt/DPC removed), raw (machine-wide formula), isr.
function Get-Load($begin, $end) {
    $total = $end.Total - $begin.Total
    if ($total -le 0) { return [pscustomobject]@{ Other = 0.0; Raw = 0.0; Isr = 0.0 } }
    $raw = ($end.Busy - $begin.Busy) - ($end.Own - $begin.Own)
    $isr = $end.Isr - $begin.Isr
    $clamp = { param($v) [Math]::Max(0.0, [Math]::Min(1.0, $v / $total)) }
    [pscustomobject]@{ Other = (& $clamp ($raw - $isr)); Raw = (& $clamp $raw); Isr = (& $clamp $isr) }
}

$start = Read-Times
$last = $start
$peak = 0.0
$rawPeak = 0.0
$isrPeak = 0.0
$intervals = 0
$clock = [Diagnostics.Stopwatch]::StartNew()
$intervalClock = [Diagnostics.Stopwatch]::StartNew()
$aborted = $false
while ($true) {
    if ($ControlSeconds -gt 0) {
        if ($clock.Elapsed.TotalSeconds -ge $ControlSeconds) { break }
    } else {
        if (Test-Path $doneFile) { break }
        if ($null -eq (Get-Process UnrealEditor -ErrorAction SilentlyContinue)) { Write-Output "editor exited"; $aborted = $true; break }
    }

    $remaining = $intervalMilliseconds - $intervalClock.Elapsed.TotalMilliseconds
    if ($remaining -gt 0) {
        Start-Sleep -Milliseconds ([int][Math]::Ceiling($remaining))
        continue
    }

    $now = Read-Times
    $intervalClock.Restart()
    $load = Get-Load $last $now
    if ($load.Other -gt $peak) { $peak = $load.Other }
    if ($load.Raw -gt $rawPeak) { $rawPeak = $load.Raw }
    if ($load.Isr -gt $isrPeak) { $isrPeak = $load.Isr }
    $intervals++
    $last = $now
}

$whole = Get-Load $start (Read-Times)
$average = $whole.Other
if ($intervals -eq 0 -or $peak -lt $average) { $peak = $average }
$verdict = if ($aborted) { "ABORTED" } elseif ($average -gt $limit -or $peak -gt $limit) { "REJECT" } else { "OK" }
$line = "otherCpuLoad {0:F3} otherCpuLoadPeak {1:F3} intervals {2} {3} | raw avg {4:F3} peak {5:F3} | interruptDpc avg {6:F3} peak {7:F3}" -f `
    $average, $peak, $intervals, $verdict, $whole.Raw, $rawPeak, $whole.Isr, $isrPeak
Set-Content -Path $outFile -Value $line
Write-Output $line
if ($aborted) { exit 1 }
