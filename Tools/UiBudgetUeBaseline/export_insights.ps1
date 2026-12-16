param([string]$WorkDir)
# 작업 폴더의 ui_budget.utrace에서 UiBudget 영역의 timing 이벤트를 ue_events.csv로 내보낸다
# (Rocks UiToolkit 50.2절 "UE 기준값"). -ExecOnAnalysisCompleteCmd는 값만 따옴표로 감싼다 — 인자 전체를
# 감싸면 UnrealInsights가 명령을 읽지 못하고 조용히 끝난다.
$insights = "C:/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealInsights.exe"
$dir = $WorkDir -replace '\\', '/'
$trace = "$dir/ui_budget.utrace"
$csv = "$dir/ue_events.csv"
if (-not (Test-Path $trace)) { Write-Error "no trace: $trace"; exit 1 }
if (Test-Path $csv) { Move-Item $csv "$dir/ue_events.$(Get-Date -Format yyyyMMddHHmmss).csv" }

$command = "TimingInsights.ExportTimingEvents $csv -columns=ThreadName,TimerName,StartTime,EndTime,Duration,Depth -threads=* -timers=* -region=UiBudget"
$argumentLine = "-OpenTraceFile=`"$trace`" -ABSLOG=`"$dir/insights.log`" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=`"$command`" -log -Messaging"
$process = Start-Process -FilePath $insights -ArgumentList $argumentLine -PassThru -WindowStyle Hidden
$process.WaitForExit()
if (-not (Test-Path $csv)) { Write-Error "export produced no csv; see $dir/insights.log"; exit 1 }
Write-Output "exported $csv"
