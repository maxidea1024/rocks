param([Parameter(Mandatory = $true)][string]$MetaCompiler)

$ErrorActionPreference = 'Stop'

function Invoke-Git([string[]]$GitArguments) {
    $start = [System.Diagnostics.ProcessStartInfo]::new('git')
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.StandardOutputEncoding = [System.Text.UTF8Encoding]::new($false, $true)
    $start.StandardErrorEncoding = [System.Text.UTF8Encoding]::new($false, $true)
    foreach ($argument in $GitArguments) { $start.ArgumentList.Add($argument) }
    $process = [System.Diagnostics.Process]::Start($start)
    if ($null -eq $process) { throw 'Could not start git.' }
    try {
        $out = $process.StandardOutput.ReadToEndAsync()
        $err = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(30000)) {
            $process.Kill($true)
            throw 'Git identity history query timed out.'
        }
        if ($process.ExitCode -ne 0) { throw "Git identity history query failed: $($err.GetAwaiter().GetResult())" }
        return $out.GetAwaiter().GetResult()
    } finally { $process.Dispose() }
}

# Uses the PR checkout's actual merge commit, both parents and the single merge base.
# Fails instead of picking one arbitrarily when there is no history or there are multiple merge bases.
$parents = (Invoke-Git -GitArguments @('rev-list', '--parents', '-n', '1', 'HEAD')).Trim().Split(' ', [StringSplitOptions]::RemoveEmptyEntries)
if ($parents.Length -ne 3) { throw 'Identity merge check requires a two-parent PR merge commit.' }
$bases = (Invoke-Git -GitArguments @('merge-base', '--all', $parents[1], $parents[2])).Trim().Split("`n", [StringSplitOptions]::RemoveEmptyEntries)
if ($bases.Length -ne 1) { throw 'Identity merge check requires exactly one merge base.' }
$revisions = @($bases[0].Trim(), $parents[1], $parents[2], $parents[0])
$sets = @()
$all = [System.Collections.Generic.SortedSet[string]]::new([StringComparer]::Ordinal)
foreach ($revision in $revisions) {
    $names = Invoke-Git -GitArguments @('ls-tree', '-r', '--name-only', '-z', $revision)
    $set = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($name in $names.Split([char]0, [StringSplitOptions]::RemoveEmptyEntries)) {
        if ($name.EndsWith('.rocksids.json', [StringComparison]::Ordinal)) {
            [void]$set.Add($name)
            [void]$all.Add($name)
        }
    }
    $sets += ,$set
}

$temporary = Join-Path ([IO.Path]::GetTempPath()) ('rocks-identity-merge-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($temporary)
try {
    # Passes every spec for each revision. MetaCompiler merges and compares per side by ID, so a PR that moved a spec to another module path
    # (ids move) is not treated as having lost IDs.
    $sides = @('--base', '--ours', '--theirs', '--merged')
    # Windows limits a command line to 32767 characters and every spec is named once per side, so the paths are relative to <temp> and
    # hold only the side and the file name (<side>/<spec>). A name that a side holds more than once gets a numbered directory.
    $compiler = [IO.Path]::GetFullPath($MetaCompiler, (Get-Location).ProviderPath)
    $arguments = @('ids', 'merge-check')
    for ($index = 0; $index -lt 4; $index++) {
        $count = 0
        $used = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        foreach ($name in $sets[$index]) {
            $relative = $sides[$index].TrimStart('-') + '/' + [IO.Path]::GetFileName($name)
            if (-not $used.Add($relative)) { $relative = "$($sides[$index].TrimStart('-'))/$count/$([IO.Path]::GetFileName($name))" }
            $file = Join-Path $temporary $relative
            [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file))
            $content = Invoke-Git -GitArguments @('show', ($revisions[$index] + ':' + $name))
            [IO.File]::WriteAllText($file, $content, [Text.UTF8Encoding]::new($false, $true))
            $arguments += @($sides[$index], $relative)
            $count++
        }
        if ($count -eq 0) { $arguments += @($sides[$index], 'none') }
    }
    Write-Host "Checking stable identity history across $($all.Count) manifest path(s)"
    Push-Location -LiteralPath $temporary
    try { & dotnet $compiler @arguments } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) { throw 'Identity merge check failed.' }
    Write-Host "Stable identity history checked: $($all.Count) manifest path(s)."
} finally {
    # Removes only the random subdirectory this script created.
    if ([IO.Directory]::Exists($temporary)) { [IO.Directory]::Delete($temporary, $true) }
}
