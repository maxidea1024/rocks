param(
    [switch] $Cook,
    [string] $Capture,
    [int] $CaptureFrame = 0
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$project = Join-Path $PSScriptRoot 'LocalSamples'
$cli = Join-Path $repo 'out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe'
$sandbox = Join-Path $repo 'out/dotnet-windows-sandbox-debug/bin/Sandbox.exe'
$turquoise = '/Game/Fab/Game/FabSamples/TurquoiseDress/TurquoiseDress/StaticMeshes/TurquoiseDress'
$scifi = '/Game/Fab/Game/FabSamples/SciFiFemale/SciFiFemale/StaticMeshes/SciFiFemale'
$scene = '/Game/SponzaMatte'
$hero = '/Game/Vanguard'
$idle = '/Game/Vanguard_Animation_0'
$required = @($turquoise, $scifi, $scene, $hero, $idle)

$ids = @{}
foreach ($line in (& $cli asset-list "--project=$project")) {
    if ($line -match '^(/Game/\S+) ([a-f0-9-]{36}) ') {
        $ids[$Matches[1]] = $Matches[2]
    }
}
if ($LASTEXITCODE -ne 0) {
    throw 'Could not read the sample project asset index.'
}
foreach ($path in $required) {
    if (!$ids.ContainsKey($path)) {
        throw "Asset $path is missing. Run the import commands in Samples/README.md."
    }
}

if ($Cook) {
    $config = Join-Path $project 'Config/CookSettings.json5'
    if (Test-Path -LiteralPath $config) {
        $settings = Get-Content -LiteralPath $config -Raw | ConvertFrom-Json -AsHashtable
    } else {
        $settings = @{alwaysCook = @()}
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $config) | Out-Null
    }
    $settings['alwaysCook'] = @(@($settings['alwaysCook']) + $required | Select-Object -Unique)
    $settings | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $config -Encoding utf8
    & $cli asset-cook --profile=Windows "--project=$project"
    if ($LASTEXITCODE -ne 0) {
        throw 'Windows cook failed.'
    }
}

$launch = @(
    '--engine', '--window', '--graphics=d3d12', '--no-splash',
    "--set=asset.cooked_root=$project/Saved/Cooked/Windows",
    '--preview-mesh', $ids[$hero], '--preview-animation', $ids[$idle],
    '--preview-placement', '285', '-35', '-146', '0', '153', '0', '0.93',
    '--preview-companion', $ids[$turquoise], '-', '551', '-106', '-146', '0', '100', '0', '1.45', '0',
    '--preview-companion', $ids[$scifi], '-', '855', '39', '-146', '0', '77', '0', '1.55', '0',
    '--preview-scene', $ids[$scene], '880', '25', '-145', '0', '-83', '0', '0.008',
    '--camera-path', 'atrium-cast'
)
if ($Capture) {
    if ($CaptureFrame -lt 1) {
        throw 'Specify a positive CaptureFrame when capturing.'
    }
    $launch += @('--capture', $Capture, '--capture-frame', $CaptureFrame, '--frames', $CaptureFrame)
}

& $sandbox @launch
exit $LASTEXITCODE
