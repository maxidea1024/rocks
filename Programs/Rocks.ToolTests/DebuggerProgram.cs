namespace Rocks.ToolTests;

/// <summary>크래시 시험이 덤프를 열고 디버거 정책을 확인하는 데 쓰는 <c>cdb.exe</c>(Debugging Tools for Windows)를 찾는다.</summary>
internal static class DebuggerProgram
{
    /// <summary><c>ROCKS_CDB</c>가 가리키는 파일, 없으면 Windows Kits의 기본 자리를 돌려준다. <c>Build/Setup.ps1</c>도 같은 순서로 찾는다.</summary>
    /// <exception cref="MissingToolException">그 자리에 파일이 없다.</exception>
    public static string Find() => Find(Environment.GetEnvironmentVariable("ROCKS_CDB"), Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86));

    internal static string Find(string? configured, string programFiles)
    {
        bool isConfigured = !string.IsNullOrEmpty(configured);
        string path = isConfigured ? configured! : Path.Combine(programFiles, "Windows Kits", "10", "Debuggers", "x64", "cdb.exe");
        if (File.Exists(path))
        {
            return path;
        }

        throw new MissingToolException("cdb.exe", (isConfigured ? "ROCKS_CDB points to a missing file: " : "It is expected at ") + path +
            ". Run Setup.bat to install Debugging Tools for Windows (a feature of the Windows SDK), or set ROCKS_CDB to an existing cdb.exe.");
    }
}
