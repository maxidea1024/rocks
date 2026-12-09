param(
    [switch] $Cook,
    [string] $Capture,
    [int] $CaptureFrame = 0,
    [switch] $FullCast,
    [switch] $FocusAnimation,
    [ValidateSet('Debug', 'Development')]
    [string] $Configuration = 'Debug'
)

$ErrorActionPreference = 'Stop'
if ($FocusAnimation -and !$FullCast) {
    throw 'FocusAnimation requires FullCast.'
}

$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$project = Join-Path $PSScriptRoot 'LocalSamples'
$cli = Join-Path $repo 'out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe'
$sandbox = Join-Path $repo "out/dotnet-windows-sandbox-$($Configuration.ToLowerInvariant())/bin/Sandbox.exe"
$turquoise = '/Game/Fab/Game/FabSamples/TurquoiseDress/TurquoiseDress/StaticMeshes/TurquoiseDress'
$scifi = '/Game/Fab/Game/FabSamples/SciFiFemale/SciFiFemale/StaticMeshes/SciFiFemale'
$scene = '/Game/SponzaMatte'
$hero = '/Game/Vanguard'
$idle = '/Game/Vanguard_Animation_0'
$heroPlacement = @('285', '-35', '-146', '-90', '153', '0', '0.01')

function New-PreviewCompanion(
    [string] $Mesh, [string] $Clip, [string] $X, [string] $Y, [string] $Z,
    [string] $Yaw, [string] $Scale, [string] $Start, [string] $Pitch = '0'
) {
    return @{Mesh = $Mesh; Clip = $Clip; Placement = @($X, $Y, $Z, $Pitch, $Yaw, '0', $Scale); Start = $Start}
}

$companions = @(
    New-PreviewCompanion $turquoise '' '551' '-106' '-146' '100' '1.45' '0'
    New-PreviewCompanion $scifi '' '855' '39' '-146' '77' '1.55' '0'
)

if ($FullCast) {
    $sparrow = '/Game/FabSparrow/Game/ParagonSparrow/Characters/Heroes/Sparrow'
    $hero = "$sparrow/Meshes/Sparrow"
    $idle = "$sparrow/Animations/idle_relaxed"
    $heroPlacement = @('285', '-35', '-146', '0', '-18', '0', '0.92')
    $companions = @(
        New-PreviewCompanion $turquoise '' '475' '-97' '-146' '100' '1.45' '0'
        New-PreviewCompanion $scifi '' '575' '78' '-146' '77' '1.55' '0'
        New-PreviewCompanion '/Game/Vanguard' '/Game/Vanguard_Animation_0' '680' '-39' '-146' '153' '0.01' '0.3' '-90'
        New-PreviewCompanion '/Game/VitaCrimson' '/Game/VitaCrimson_Animation_0' '790' '93' '-146' '156' '0.93' '0.8'
        New-PreviewCompanion '/Game/UnityChan' '/Game/UnityChan_Animation_0' '915' '-86' '-146' '-27' '1.07' '0.2'
        New-PreviewCompanion '/Game/VictoriaRubin' '/Game/VictoriaRubin_Animation_0' '1020' '82' '-146' '172' '0.95' '0.8'
        New-PreviewCompanion '/Game/DarknessShibu' '/Game/DarknessShibu_Animation_0' '1150' '-105' '-146' '164' '0.99' '5'
        New-PreviewCompanion '/Game/Hana' '/Game/Hana_Animation_0' '1260' '83' '-146' '0' '0.93' '0.4'
        New-PreviewCompanion '/Game/Vita' '/Game/Vita_Animation_0' '1385' '-91' '-146' '174' '0.93' '0.8'
    )
}

$required = @($scene, $hero, $idle)
foreach ($companion in $companions) {
    $required += $companion.Mesh
    if ($companion.Clip) {
        $required += $companion.Clip
    }
}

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
    '--preview-scene', $ids[$scene], '880', '25', '-145', '0', '-83', '0', '0.008',
    '--camera-path', 'atrium-cast'
)
$launch += @('--preview-placement') + $heroPlacement
foreach ($companion in $companions) {
    $clip = if ($companion.Clip) { $ids[$companion.Clip] } else { '-' }
    $launch += @('--preview-companion', $ids[$companion.Mesh], $clip) +
        $companion.Placement + @($companion.Start)
}
if ($FocusAnimation) {
    $launch += '--preview-focus-animation'
}
if ($Capture) {
    if ($CaptureFrame -lt 1) {
        throw 'Specify a positive CaptureFrame when capturing.'
    }
    $launch += @('--capture', $Capture, '--capture-frame', $CaptureFrame, '--frames', $CaptureFrame)
}

& $sandbox @launch
exit $LASTEXITCODE
