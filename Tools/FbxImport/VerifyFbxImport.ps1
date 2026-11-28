#requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Commandlet,
    [Parameter(Mandatory)][string] $Archive
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$command = (Resolve-Path -LiteralPath $Commandlet).Path
$archiveFile = (Resolve-Path -LiteralPath $Archive).Path
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$manifest = Get-Content (Join-Path $repo 'Engine/Source/ThirdParty/Ufbx/ThirdParty.json') -Raw | ConvertFrom-Json
if ((Get-FileHash -LiteralPath $archiveFile -Algorithm SHA256).Hash -ne $manifest.source.sha256) {
    throw "Expected ufbx $($manifest.version) archive with SHA-256 $($manifest.source.sha256)"
}

# Each run keeps its inputs, editor assets and cooked packages together for inspection.
$project = Join-Path $repo ('out/fbx-cases-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path "$project/Content", "$project/Config/TargetProfiles" -Force
Write-Host "FBX verification project: $project"
$corpus = Join-Path $project "$($manifest.upstreamDirectory)/data"

[IO.File]::WriteAllText("$project/Cases.rocksproject", '{"fileVersion":1,"engineVersion":"0.1","modules":[]}')
[IO.File]::WriteAllText("$project/Config/TargetProfiles/Windows.json", '{"graphicsBackends":[],"shaderFormats":{}}')
[IO.File]::WriteAllText("$project/Config/CookSettings.json", '{"alwaysCook":["/Game/SM_Cube","/Game/SK_Rig","/Game/AS_Spin"]}')

function Invoke-Asset([string[]] $Arguments, [string] $ExpectedError) {
    $lines = @(& $command @Arguments "--project=$project" 2>&1)
    $code = $LASTEXITCODE
    $message = ($lines -join [Environment]::NewLine).Trim()
    if ($ExpectedError) {
        if ($code -eq 0 -or $message -notmatch (': ' + [regex]::Escape($ExpectedError) + ':')) {
            throw "Expected $ExpectedError from [$Arguments], exit $code. $message"
        }
    } elseif ($code -ne 0) {
        throw "[$Arguments] exited $code. $message"
    }
    return $message
}

function Assert-Case([bool] $Passed, [string] $Description) {
    if (!$Passed) { throw $Description }
}

function Read-OutputId([string] $Message, [string] $Label) {
    $idPattern = '[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}'
    if ($Message -cmatch ('(?m)^' + [regex]::Escape($Label) + ' (' + $idPattern + ')\r?$')) {
        return $Matches[1]
    }
    throw "Missing output '$Label <AssetId>' in $Message"
}

function Read-Asset([string] $Name) {
    Invoke-Asset @('asset-info', "/Game/$Name", '--json') | ConvertFrom-Json
}

function Import-Mesh([string] $Name, [string] $Fixture, [string] $Importer = '') {
    $arguments = @('asset-import', "/Game/$Name", (Join-Path $corpus "$Fixture.fbx"))
    if ($Importer) { $arguments += "--importer=$Importer" }
    Invoke-Asset $arguments
}

function Read-ObjCounts([string] $Reference) {
    $vertices = 0
    $faces = 0
    $triangles = 0
    foreach ($line in [IO.File]::ReadLines((Join-Path $corpus "$Reference.obj"))) {
        if ($line -match '^v\s') {
            $vertices++
        } elseif ($line -match '^f\s') {
            $faces++
            $triangles += ($line.Trim() -split '\s+').Count - 3
        }
    }
    return @($vertices, $faces, $triangles)
}

# Each row checks control points, original polygons and triangulated faces, in that order.
$cases = @(
    @('Cube', 'maya_cube_7400_binary', 8, 6, 12, 'maya_cube'),
    @('CubeAscii', 'maya_cube_7400_ascii', 8, 6, 12, 'maya_cube'),
    @('LegacyAscii', 'maya_cube_6100_ascii', 8, 6, 12, 'maya_cube'),
    @('LegacyBinary', 'maya_cube_6100_binary', 8, 6, 12, 'maya_cube'),
    @('CubeBigEndian', 'maya_cube_big_endian_7500_binary', 8, 6, 12, 'maya_cube'),
    @('MaxAscii', 'max_geometry_transform_instances_7700_ascii', 32, 24, 48, 'max_geometry_transform_instances'),
    @('MaxBinary', 'max_geometry_transform_instances_7700_binary', 32, 24, 48, 'max_geometry_transform_instances'),
    @('MaxMaterials', 'max_instanced_material_7700_binary', 24, 36, 36),
    @('Instances', 'blender_293_instancing_7400_binary', 4056, 4000, 7744, 'blender_293_instancing'),
    @('Uvs', 'maya_uv_sets_7500_binary', 8, 6, 12),
    @('Colors', 'blender_279_color_sets_7400_binary', 8, 6, 12),
    @('Sculpt', 'zbrush_vertex_color_7500_ascii', 6, 8, 8, 'zbrush_vertex_color'),
    @('Concave', 'blender_300_ngon_e_7400_binary', 12, 1, 10),
    @('Irregular', 'blender_300_ngon_irregular_7400_binary', 49, 4, 41),
    @('MotionBuilder', 'motionbuilder_smoothing_7700_binary', 8, 6, 12),
    @('Mirrored', 'blender_340_mirrored_normals_7400_binary', 549, 500, 968, 'blender_340_mirrored_normals'),
    @('Suzanne', 'blender_suzanne_multimaterial_7400_binary', 507, 500, 968),
    @('Pivot', 'maya_advanced_skinned_pivot_7700_binary', 20, 18, 36, 'maya_advanced_skinned_pivot', 'fbx_skeletal_mesh'),
    @('Rig', 'blender_279_sausage_7400_binary', 290, 288, 576, '', 'fbx_skeletal_mesh')
)

$rejected = @(
    @('Morph', 'maya_blend_shape_cube_7700_binary', 'fbx_static_mesh', 'UnsupportedSourceLayout'),
    @('Lod', 'maya_lod_group_7500_binary', 'fbx_static_mesh', 'UnsupportedSourceLayout'),
    @('SharedSkin', 'maya_instanced_skin_7700_binary', 'fbx_skeletal_mesh', 'UnsupportedSourceLayout'),
    @('Unweighted', 'blender_293_half_skinned_7400_binary', 'fbx_skeletal_mesh', 'InvalidMeshData')
)

$pairs = @(
    'maya_pivots_6100', 'maya_pivots_7500',
    'maya_pivot_offset_6100', 'maya_pivot_offset_7700',
    'maya_polygon_hole_6100', 'maya_polygon_hole_7700',
    'maya_color_sets_6100', 'maya_color_sets_7500',
    'maya_uv_and_color_sets_6100', 'maya_uv_and_color_sets_7500',
    'max_tangent_sign_6100', 'max_tangent_sign_7700', 'maya_tangent_sign_mixed_split_7700',
    'maya_advanced_skinned_pivot_6100', 'maya_advanced_skinned_pivot_7700',
    'motionbuilder_smoothing_7700',
    'max_geometry_transform_instances_6100', 'max_geometry_transform_instances_7700'
)

$files = @('maya_game_sausage_7500_ascii.fbx', 'blender_suzanne_multimaterial_reorder_7400_binary.fbx')
foreach ($row in $cases) {
    $files += $row[1] + '.fbx'
    if ($row.Count -ge 6 -and $row[5]) { $files += $row[5] + '.obj' }
}
foreach ($row in $rejected) { $files += $row[1] + '.fbx' }
foreach ($pair in $pairs) {
    $files += "${pair}_ascii.fbx", "${pair}_binary.fbx"
}

$members = @($files | Sort-Object -Unique | ForEach-Object { "$($manifest.upstreamDirectory)/data/$_" })
& tar -xf $archiveFile -C $project @members
if ($LASTEXITCODE) { throw "Could not extract fixtures from $archiveFile" }

$mesh = @{}
$imports = @{}
foreach ($row in $cases) {
    $name, $fixture, $vertices, $polygons, $triangles, $reference, $importer = $row
    $imports[$name] = Import-Mesh $name $fixture $importer
    $savedName = if ($importer -eq 'fbx_skeletal_mesh') { "SK_$name" } else { "SM_$name" }
    $null = Read-OutputId $imports[$name] "asset-import: /Game/$savedName"
    $mesh[$name] = Read-Asset $savedName
    $source = $mesh[$name].sourceLods[0].source
    $counts = @($source.vertexCount, $source.polygonCount, $source.triangleCount) -join '/'
    Assert-Case ($counts -eq "$vertices/$polygons/$triangles") "$fixture vertex/polygon/triangle counts: $counts"
    if ($reference) {
        $obj = Read-ObjCounts $reference
        # Some reference DCCs write triangulated OBJ. Only FBX preserves original polygons.
        Assert-Case ($vertices -eq $obj[0] -and $triangles -eq $obj[2]) "$fixture disagrees with $reference.obj"
    }
    Write-Host "$fixture $counts"
}

foreach ($pair in @(@('Cube', 'CubeAscii'), @('Cube', 'CubeBigEndian'), @('MaxAscii', 'MaxBinary'))) {
    $a = $mesh[$pair[0]].sourceLods[0].source
    $b = $mesh[$pair[1]].sourceLods[0].source
    Assert-Case ($a.topology.sha256 -eq $b.topology.sha256) "$pair topology differs"
    $attributes = @('Position')
    if ($pair[0] -eq 'Cube') { $attributes += 'Normal' }
    foreach ($attr in $attributes) {
        $x = $a.attributes | Where-Object name -eq $attr
        $y = $b.attributes | Where-Object name -eq $attr
        Assert-Case ($x.data.sha256 -and $x.data.sha256 -eq $y.data.sha256) "$pair $attr differs"
    }
}
$uv = $mesh['Uvs'].sourceLods[0].source.attributes | Where-Object name -eq TexCoord
Assert-Case ($uv.channels -eq 3) 'Maya UV sets lost'
$colors = @($mesh['Colors'].sourceLods[0].source.attributes | Where-Object { $_.name -eq 'Color' -or $_.name -like 'Fbx.ColorSet.*' })
Assert-Case ($colors.Count -eq 3 -and @($colors.data.sha256 | Sort-Object -Unique).Count -eq 3) 'Blender color sets lost or aliased'
Assert-Case (($colors.name -join ',') -ceq 'Color,Fbx.ColorSet.1.White,Fbx.ColorSet.2.Black') 'Blender color set labels changed'
Assert-Case ('Color' -in $mesh['Sculpt'].sourceLods[0].source.attributes.name) 'ZBrush color set lost'
Assert-Case (($mesh['MaxMaterials'].materialSlots.importedSlotName | Sort-Object) -join ',' -ceq 'BlueMat,GreenMat,RedMat') 'Incorrect per-instance materials'

# Change an editor-facing slot name, then load the DCC version with reordered materials.
$null = Invoke-Asset @('asset-set', '/Game/SM_Suzanne', 'materialSlots[0].slotName=StudioOverride')
$slot = $mesh['Suzanne'].materialSlots[0].importedSlotName
$reimport = Invoke-Asset @('asset-reimport', '/Game/SM_Suzanne', "--source=$corpus/blender_suzanne_multimaterial_reorder_7400_binary.fbx")
$id = Read-OutputId $imports['Suzanne'] 'asset-import: /Game/SM_Suzanne'
Assert-Case ((Read-OutputId $reimport 'asset-reimport: /Game/SM_Suzanne') -eq $id) 'Material reimport changed the mesh ID'
$updated = (Read-Asset 'SM_Suzanne').materialSlots
Assert-Case (($updated.importedSlotName | Sort-Object) -join ',' -ceq 'LeftEar,LeftEye,Monkey,Nose,Pupil,RightEar,RightEye') 'Changed material membership'
Assert-Case (($updated | Where-Object importedSlotName -eq $slot).slotName -ceq 'StudioOverride') "Lost slot override for $slot"

$rigOutput = $imports['Rig']
$skeleton = Read-OutputId $rigOutput 'asset-import: output Skeleton /Game/SKEL_Rig'
$rigId = Read-OutputId $rigOutput 'asset-import: /Game/SK_Rig'
$rigAgain = Invoke-Asset @('asset-reimport', '/Game/SK_Rig')
Assert-Case ((Read-OutputId $rigAgain 'asset-reimport: output Skeleton /Game/SKEL_Rig') -eq $skeleton) 'Rig reimport changed its auxiliary Skeleton ID'
Assert-Case ((Read-OutputId $rigAgain 'asset-reimport: /Game/SK_Rig') -eq $rigId) 'Rig reimport changed its primary ID'
$bones = (Read-Asset 'SKEL_Rig').bones.bones
Assert-Case (($bones.name -join ',') -ceq 'Skeleton,Bottom,Middle,Top,Top_end') 'Unexpected bones from Blender armature'
Assert-Case (($bones.parentIndex -join ',') -eq '-1,0,1,2,3') 'Blender armature parent chain changed'
$spinInput = Join-Path $corpus 'blender_279_sausage_7400_binary.fbx'
$spin = Invoke-Asset @('asset-import', '/Game/Spin', $spinInput, '--importer=fbx_animation', "--targetSkeleton=$skeleton", '--take=Skeleton|Spin')
$spinId = Read-OutputId $spin 'asset-import: /Game/AS_Spin'
$spinAgain = Invoke-Asset @('asset-reimport', '/Game/AS_Spin')
Assert-Case ((Read-OutputId $spinAgain 'asset-reimport: /Game/AS_Spin') -eq $spinId) 'Animation reimport changed the clip ID'
$animation = (Read-Asset 'AS_Spin').source
$duration = $animation.frameCount * $animation.frameRate.denominator / $animation.frameRate.numerator
Assert-Case ([math]::Abs($duration - 19/24) -lt 0.000001) "Spin interval: $duration s"
Assert-Case ($animation.boneTracks.Count -eq 5 -and ($animation.boneTracks | Where-Object bone -eq Bottom).rotation.rawBytes -gt 16) 'Missing Spin bone motion'

# One folder can hold all four asset types with the same stem, even with a prefix in the folder name.
$folder = 'Review/SM_Props'
$nestedStatic = Import-Mesh "$folder/SM_Crate" 'maya_cube_7400_binary'
$crateId = Read-OutputId $nestedStatic "asset-import: /Game/$folder/SM_Crate"
$nestedRig = Import-Mesh "$folder/sm_SK_Crate" 'blender_279_sausage_7400_binary' 'fbx_skeletal_mesh'
$null = Read-OutputId $nestedRig "asset-import: /Game/$folder/SK_Crate"
$crateSkeleton = Read-OutputId $nestedRig "asset-import: output Skeleton /Game/$folder/SKEL_Crate"
$nestedClip = Invoke-Asset @('asset-import', "/Game/$folder/AS_Crate", $spinInput, '--importer=fbx_animation', "--targetSkeleton=$crateSkeleton", '--take=Skeleton|Spin')
$null = Read-OutputId $nestedClip "asset-import: /Game/$folder/AS_Crate"

# A bare request resolves to the occupied primary path. Check the indexed identities and the bytes.
$listed = Invoke-Asset @('asset-list', "--under=/Game/$folder")
Assert-Case ($listed.Contains("/Game/$folder/SM_Crate $crateId ")) 'Missing indexed static mesh'
Assert-Case (($listed -split '\r?\n').Count -eq 4) 'Unexpected nested packages'
$crateFile = Join-Path $project "Content/$folder/SM_Crate.rasset"
$crateHash = (Get-FileHash -LiteralPath $crateFile).Hash
$null = Invoke-Asset @('asset-import', "/Game/$folder/Crate", "$corpus/zbrush_vertex_color_7500_ascii.fbx") 'DuplicatePath'
$null = Invoke-Asset @('asset-import', "/Game/$folder/skEL_aS_", "$corpus/maya_cube_7400_binary.fbx") 'InvalidPath'
Assert-Case ((Invoke-Asset @('asset-list', "--under=/Game/$folder")) -ceq $listed) 'Primary collision changed the package IDs'
Assert-Case ((Get-FileHash -LiteralPath $crateFile).Hash -eq $crateHash) 'Primary collision changed the existing package'

# Occupy just the Skeleton name. The failed rig import must leave no primary mesh or replacement.
$occupied = Invoke-Asset @('asset-duplicate', "/Game/$folder/SKEL_Crate", "/Game/$folder/SKEL_Blocked")
$blockedId = Read-OutputId $occupied "/Game/$folder/SKEL_Blocked"
$blockedFile = Join-Path $project "Content/$folder/SKEL_Blocked.rasset"
$blockedHash = (Get-FileHash -LiteralPath $blockedFile).Hash
$listed = Invoke-Asset @('asset-list', "--under=/Game/$folder")
Assert-Case ($listed.Contains("/Game/$folder/SKEL_Blocked $blockedId ")) 'Missing indexed Skeleton'
$null = Invoke-Asset @('asset-import', "/Game/$folder/Blocked", $spinInput, '--importer=fbx_skeletal_mesh') 'DuplicatePath'
Assert-Case ((Invoke-Asset @('asset-list', "--under=/Game/$folder")) -ceq $listed) 'Auxiliary collision changed the package IDs'
Assert-Case ((Get-FileHash -LiteralPath $blockedFile).Hash -eq $blockedHash) 'Auxiliary collision changed the existing Skeleton'
Assert-Case (!(Test-Path -LiteralPath "$project/Content/$folder/SK_Blocked.rasset")) 'Auxiliary collision left a primary file'

# A 60-byte stem fits the SK_ leaf but exceeds the 64-byte component limit with SKEL_.
$longStem = 'X' * 60
$null = Invoke-Asset @('asset-import', "/Game/$folder/$longStem", $spinInput, '--importer=fbx_skeletal_mesh') 'InvalidPath'
Assert-Case ((Invoke-Asset @('asset-list', "--under=/Game/$folder")) -ceq $listed) 'Oversized Skeleton name left a partial package'

# Reimport keeps a studio rename. A new bare request must respect the alias at the former path.
$null = Invoke-Asset @('asset-move', "/Game/$folder/SM_Crate", "/Game/$folder/StudioCrate")
$renamed = Invoke-Asset @('asset-reimport', "/Game/$folder/StudioCrate")
Assert-Case ((Read-OutputId $renamed "asset-reimport: /Game/$folder/StudioCrate") -eq $crateId) 'Reimport changed the renamed asset'
$null = Invoke-Asset @('asset-import', "/Game/$folder/Crate", "$corpus/maya_cube_7400_binary.fbx") 'DuplicatePath'
Assert-Case (!(Test-Path -LiteralPath $crateFile)) 'Import recreated a file at its alias'

foreach ($row in $rejected) {
    $name, $fixture, $importer, $diagnostic = $row
    $null = Invoke-Asset @('asset-import', "/Game/$name", "$corpus/$fixture.fbx", "--importer=$importer") $diagnostic
    Assert-Case (@(Get-ChildItem -LiteralPath "$project/Content" -Filter "*$name*.rasset").Count -eq 0) "Partial $name package"
}

# Add one unskinned triangle to a valid ASCII rig. Both importer choices must reject the mixed scene.
$mixed = [IO.File]::ReadAllText("$corpus/maya_game_sausage_7500_ascii.fbx")
$objects = @'
    Geometry: 41, "Geometry::Extra", "Mesh" {
        Vertices: *9 { a: 0,0,0,1,0,0,0,1,0 }
        PolygonVertexIndex: *3 { a: 0,1,-3 }
    }
    Model: 42, "Model::Extra", "Mesh" { }
'@
$links = @'
    C: "OO",41,42
    C: "OO",42,0
'@
$mixed = $mixed -replace '(?m)^Objects:\s*\{', ('$0' + [Environment]::NewLine + $objects)
$mixed = $mixed -replace '(?m)^Connections:\s*\{', ('$0' + [Environment]::NewLine + $links)
[IO.File]::WriteAllText("$project/Mixed.fbx", $mixed)
foreach ($importer in @('fbx_static_mesh', 'fbx_skeletal_mesh')) {
    $null = Invoke-Asset @('asset-import', '/Game/Mixed', "$project/Mixed.fbx", "--importer=$importer") 'UnsupportedSourceLayout'
    Assert-Case (@(Get-ChildItem -LiteralPath "$project/Content" -Filter '*Mixed*.rasset').Count -eq 0) 'Partial mixed package'
}

# Truncate a binary rig. A failed reimport must preserve the entire primary/auxiliary pair.
$bad = Join-Path $project 'Damaged.fbx'
[IO.File]::WriteAllBytes($bad, [IO.File]::ReadAllBytes($spinInput)[0..39])
$rigFiles = "$project/Content/SK_Rig.rasset", "$project/Content/SKEL_Rig.rasset"
$before = @(Get-FileHash -LiteralPath $rigFiles)
$record = Invoke-Asset @('asset-info', '/Game/SK_Rig', '--import')
$null = Invoke-Asset @('asset-reimport', '/Game/SK_Rig', "--source=$bad") 'InvalidSource'
$after = @(Get-FileHash -LiteralPath $rigFiles)
Assert-Case ($before.Count -eq 2 -and ($after.Hash -join ',') -eq ($before.Hash -join ',')) 'Corrupt input changed the rig packages'
Assert-Case ((Invoke-Asset @('asset-info', '/Game/SK_Rig', '--import')) -ceq $record) 'Corrupt input changed the import record'
$null = Invoke-Asset @('asset-import', '/Game/Damaged', $bad, '--importer=fbx_skeletal_mesh') 'InvalidSource'
Assert-Case (@(Get-ChildItem -LiteralPath "$project/Content" -Filter '*Damaged*.rasset').Count -eq 0) 'Partial import of a damaged rig'

$null = Invoke-Asset @('asset-cook', '--profile=Windows')
$report = Get-Content "$project/Saved/Cooked/Windows/CookReport.json" -Raw | ConvertFrom-Json
Assert-Case ($report.published -and $report.targets -eq 4 -and $report.cooked -eq 4) 'Expected the static mesh, rig, Skeleton and clip to cook'
Assert-Case (@($report.diagnostics | Where-Object code -eq UnsupportedSetting).Count -eq 0) 'Unexpected LOD reduction or other unsupported cook setting'
foreach ($row in @(@('SM_Cube', 1), @('SK_Rig', 2), @('SKEL_Rig', 1), @('AS_Spin', 2))) {
    $name, $packages = $row
    $loaded = Invoke-Asset @('asset-load-cooked', '--profile=Windows', "/Game/$name")
    Assert-Case ($loaded.EndsWith("(/Game/$name) packages $packages")) "Incorrect loaded dependency count: $loaded"
}
$null = Invoke-Asset @('asset-cook', '--profile=Windows')
$repeat = Get-Content "$project/Saved/Cooked/Windows/CookReport.json" -Raw | ConvertFrom-Json
Assert-Case ($repeat.published -and $repeat.targets -eq 4 -and $repeat.reused -eq 4 -and $repeat.cooked -eq 0) 'Unchanged packages were rebuilt'

# Reopen both encodings of the same DCC export and compare serialized mesh data.
foreach ($pair in $pairs) {
    $importer = if ($pair.StartsWith('maya_advanced_skinned_pivot_')) { 'fbx_skeletal_mesh' } else { 'fbx_static_mesh' }
    $prefix = if ($importer -eq 'fbx_skeletal_mesh') { 'SK_' } else { 'SM_' }
    $a, $b = foreach ($encoding in @('ascii', 'binary')) {
        $fixture = "${pair}_$encoding"
        $result = Import-Mesh $fixture $fixture $importer
        $null = Read-OutputId $result "asset-import: /Game/$prefix$fixture"
        (Read-Asset "$prefix$fixture").sourceLods[0].source
    }

    foreach ($field in @('vertexCount', 'polygonCount', 'triangleCount')) {
        Assert-Case ($a.$field -eq $b.$field) "$pair differs in $field"
    }

    Assert-Case ($a.topology.sha256 -and $a.topology.sha256 -eq $b.topology.sha256) "$pair topology differs"
    $attributesA = $a.attributes | ForEach-Object { "$($_.name)/$($_.channels)" }
    $attributesB = $b.attributes | ForEach-Object { "$($_.name)/$($_.channels)" }
    Assert-Case (($attributesA -join ',') -ceq ($attributesB -join ',')) "$pair channel layout differs"
    $hardA = ($a.attributes | Where-Object name -eq IsHard).data.sha256
    $hardB = ($b.attributes | Where-Object name -eq IsHard).data.sha256
    Assert-Case ($hardA -and $hardA -eq $hardB) "$pair hardness differs"
}

Write-Host "FBX import, output naming, collision handling, reimport, cook, runtime load and $($pairs.Count) ASCII/binary comparisons passed."
