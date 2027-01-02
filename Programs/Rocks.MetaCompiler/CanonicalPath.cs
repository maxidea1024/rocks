using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

/// <summary>각 상위 구성 요소까지 symbolic link를 풀어 별칭 경로를 비교한다.</summary>
internal static class CanonicalPath
{
    /// <summary>
    /// symbolic link를 모두 푼 절대 경로다. 구성 요소마다 파일 시스템을 보므로 실행마다 결과를 기억한다(<see cref="MetaRunRecorder.CanonicalPaths"/> —
    /// 실행 중 입력 트리는 바뀌지 않는다, 빌드가 끝에 안정 검사로 확인한다). MCS0 측정에서 AST 해석 중 호출이 실행마다 수천–십만 번이었고 전체 메타
    /// 시간의 1/3이었다(Docs/Design/MetaCompilerSpeed.ko.md 1.4절). 실제로 푼 횟수와 시간을 실행 기록기에 더한다.
    /// </summary>
    public static string Resolve(string path)
    {
        MetaRunRecorder? recorder = MetaRunRecorder.Current;
        if (recorder is null)
        {
            return Resolve(path, 0);
        }

        string full = Path.GetFullPath(path);
        if (recorder.CanonicalPaths.TryGetValue(full, out string? known))
        {
            return known;
        }

        long start = System.Diagnostics.Stopwatch.GetTimestamp();
        string resolved = Resolve(full, 0);
        recorder.AddCanonicalPathResolve(System.Diagnostics.Stopwatch.GetTimestamp() - start);
        recorder.CanonicalPaths.TryAdd(full, resolved);
        return resolved;
    }

    private static string Resolve(string path, int depth)
    {
        if (depth > 40)
        {
            throw new IOException("Too many symbolic links while resolving: " + path);
        }

        string full = Path.GetFullPath(path);
        string root = Path.GetPathRoot(full) ?? throw new IOException("Path has no filesystem root: " + full);
        string current = root;
        foreach (string component in full[root.Length..].Split(
            [Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], StringSplitOptions.RemoveEmptyEntries))
        {
            string candidate = Path.Combine(current, component);
            FileSystemInfo? entry = PathProbe.IsDirectory(candidate) ? new DirectoryInfo(candidate) :
                PathProbe.IsFile(candidate) ? new FileInfo(candidate) : null;
            FileSystemInfo? target = entry?.ResolveLinkTarget(returnFinalTarget: true);
            current = target is null ? candidate : Resolve(target.FullName, depth + 1);
        }

        return Path.GetFullPath(current);
    }

    public static bool Equals(string left, string right) => string.Equals(Resolve(left), Resolve(right),
        OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);
}
