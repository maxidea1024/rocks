namespace Rocks.Tooling.Common;

/// <summary>
/// Win32 함수를 직접 부를 때 쓰는 경로다. .NET 파일 API는 긴 경로를 스스로 바꾸지만 직접 부르는 Win32 함수는 MAX_PATH(260자)를 넘는 경로를 찾지 못한다.
/// </summary>
public static class WindowsPath
{
    /// <summary>이보다 짧은 전체 경로는 그대로 넘겨도 된다(MAX_PATH에서 끝 0을 뺀 값보다 작다).</summary>
    public const int ShortPathLimit = 248;

    /// <summary>확장 길이 경로다(<c>\\?\C:\…</c>, UNC는 <c>\\?\UNC\서버\…</c>).</summary>
    public static string Extended(string path)
    {
        string full = Path.GetFullPath(path);
        return full.StartsWith(@"\\?\", StringComparison.Ordinal) ? full
            : full.StartsWith(@"\\", StringComparison.Ordinal) ? @"\\?\UNC\" + full[2..]
            : @"\\?\" + full;
    }
}
