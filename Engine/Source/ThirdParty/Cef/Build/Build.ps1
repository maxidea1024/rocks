# Packs the prebuilt CEF (Chromium Embedded Framework) runtime files for Windows x64 and builds the Chromium child process program
# (RocksWebHelper.cpp). Same role as UE 5.8 ThirdParty/CEF3 (prebuilt distribution) with EpicWebHelper. Chromium itself is not built: the manifest
# build sources are the pinned minimal distributions of cef-builds.spotifycdn.com. The main source is the macOS distribution (its headers have LF
# line endings and are the committed ones), and the Windows distribution is the dependency at windows/.
# Everything under redist/ of the archive is copied next to every executable that links the Cef module, with the same relative path.
# Grammatical gender variants of the locale files are left out (they fall back to the plain locale). Does not publish.
#
# Usage: pwsh Engine/Source/ThirdParty/Cef/Build/Build.ps1 [-WorkDirectory C:\rtb\Cef] [-OutputDirectory <dir>]
# Requires: Visual Studio C++ tools and the Windows SDK, tar with bzip2 support (the tar.exe of Windows).
param(
    [string] $WorkDirectory = (Join-Path ([IO.Path]::GetPathRoot($PSScriptRoot)) 'rtb\Cef'),
    [string] $OutputDirectory = '')

. (Join-Path $PSScriptRoot '../../../../../Build/ThirdPartyTools/ToolBuild.ps1')
$library = Split-Path -Parent $PSScriptRoot
$manifest = Read-RocksToolManifest $library
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path $WorkDirectory 'archives'
}

$source = Initialize-RocksSourceTree -Manifest $manifest -LibraryDirectory $library -WorkDirectory $WorkDirectory
$windows = Join-Path $source 'windows'
# The only committed header that exists only in the Windows distribution.
Copy-Item -LiteralPath (Join-Path $windows 'include/internal/cef_types_win.h') -Destination (Join-Path $source 'include/internal')
Assert-RocksCommittedFiles -Manifest $manifest -LibraryDirectory $library -SourceDirectory $source
Import-RocksMsvcEnvironment

$stage = Join-Path $WorkDirectory 'stage'
if (Test-Path -LiteralPath $stage) {
    Remove-Item -LiteralPath $stage -Recurse -Force
}

$cef = Join-Path $stage 'redist/Cef'
New-Item -ItemType Directory -Force -Path (Join-Path $cef 'locales') | Out-Null
foreach ($name in 'chrome_elf.dll', 'd3dcompiler_47.dll', 'dxcompiler.dll', 'libcef.dll', 'v8_context_snapshot.bin',
    'vk_swiftshader.dll', 'vk_swiftshader_icd.json', 'vulkan-1.dll') {
    Copy-Item -LiteralPath (Join-Path $windows "Release/$name") -Destination $cef
}

foreach ($name in 'chrome_100_percent.pak', 'chrome_200_percent.pak', 'icudtl.dat', 'resources.pak') {
    Copy-Item -LiteralPath (Join-Path $windows "Resources/$name") -Destination $cef
}

Get-ChildItem -LiteralPath (Join-Path $windows 'Resources/locales') -Filter *.pak |
    Where-Object { $_.BaseName -notmatch '_(FEMININE|MASCULINE|NEUTER)$' } |
    Copy-Item -Destination (Join-Path $cef 'locales')
Copy-Item -LiteralPath (Join-Path $windows 'CREDITS.html') -Destination $cef
Copy-Item -LiteralPath (Join-Path $windows 'LICENSE.txt') -Destination $stage

# Chromium reads the real Windows version only when the program declares support for it, and long paths need the opt-in.
$build = Join-Path $WorkDirectory 'build'
New-Item -ItemType Directory -Force -Path $build | Out-Null
$programManifest = Join-Path $build 'RocksWebHelper.manifest'
[IO.File]::WriteAllText($programManifest, @'
<?xml version="1.0" encoding="utf-8"?>
<assembly manifestVersion="1.0" xmlns="urn:schemas-microsoft-com:asm.v1">
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
    <application>
      <supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/>
    </application>
  </compatibility>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
      <longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware>
    </windowsSettings>
  </application>
</assembly>
'@)
$define = @($manifest.consumerDefines | ForEach-Object { "/D$_" })
cl /nologo /std:c++20 /O2 /MT /W4 /WX /GR- /GS /guard:cf /DNDEBUG /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS @define `
    /I $source "/Fo$build\" (Join-Path $PSScriptRoot 'RocksWebHelper.cpp') `
    /link /SUBSYSTEM:WINDOWS /GUARD:CF /STACK:8388608 /OPT:REF /OPT:ICF /MANIFEST:EMBED "/MANIFESTINPUT:$programManifest" `
    "/OUT:$(Join-Path $cef 'RocksWebHelper.exe')" (Join-Path $windows 'Release/libcef.lib')

$files = @{ 'LICENSE.txt' = 'notice' }
Get-ChildItem -LiteralPath (Join-Path $stage 'redist') -Recurse -File | ForEach-Object {
    $files[[IO.Path]::GetRelativePath($stage, $_.FullName).Replace('\', '/')] = 'redist'
}

New-RocksToolArchive -Manifest $manifest -StageDirectory $stage -OutputDirectory $OutputDirectory -Files $files | Out-Null
