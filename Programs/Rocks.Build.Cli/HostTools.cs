namespace Rocks.Build.Cli;

/// <summary>
/// 빌드가 쓰는 Rocks의 도구(<c>out/dotnet/bin</c>의 C# 프로그램)다. 도구를 처음 쓰거나 빌드 입력으로 해시하기 전에 <see cref="Require"/>로 있는지 본다 —
/// 새 작업 사본에서 <c>Rocks.Build.Cli</c>만 지으면 다른 도구가 없고, 그대로 두면 "입력이 없다"는 오류만 나온다. 사용 예:
/// <code>
/// HostTools.Require(compilerTool);
/// string toolId = session.ToolId(compilerTool);
/// </code>
/// </summary>
internal static class HostTools
{
    private const string OutputDirectory = "out/dotnet/bin";

    public static string PathOf(string root, string name) => Path.Combine(root, OutputDirectory, name, "Debug/net10.0", name + ".dll");

    /// <summary>도구가 없으면 경로와 만드는 방법을 적은 오류를 던진다.</summary>
    /// <exception cref="FileNotFoundException">도구 파일이 없다.</exception>
    public static void Require(string tool)
    {
        if (File.Exists(tool))
        {
            return;
        }

        string path = tool.Replace('\\', '/');
        string advice = path.Contains($"/{OutputDirectory}/", StringComparison.OrdinalIgnoreCase)
            ? " Build the host tools first: dotnet msbuild Rocks.proj -t:BootstrapTools -p:Configuration=Debug"
            : path.Contains("/Tools/", StringComparison.OrdinalIgnoreCase) ? " The installed SDK is incomplete; install it again." : "";
        throw new FileNotFoundException($"The build tool {Path.GetFileNameWithoutExtension(tool)} does not exist: {tool}.{advice}", tool);
    }
}
