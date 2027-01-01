using System.Collections;
using System.Text;
using Rocks.Tooling.Common;

/// <summary>직접 만든 Windows 빌드 환경을 실제 설치에서 <c>VsDevCmd.bat</c>의 값과 견준다(Docs/Design/WindowsBuildEnvironment.ko.md 6절).</summary>
internal static class WindowsEnvironmentTests
{
    // VsDevCmd.bat은 바쁜 PC에서 몇 분이 걸린다(그 문서 2절). 시험이 그 때문에 실패하지 않게 넉넉히 준다.
    private static readonly TimeSpan ScriptLimit = TimeSpan.FromMinutes(30);

    // 도구와 시험 가운데 VsDevCmd.bat을 실행하는 곳은 여기뿐이다. Visual Studio가 배치나 순서를 바꾸면 이 시험이 알린다.
    public static async Task RunAsync(Action<string> pass)
    {
        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        var environment = new Dictionary<string, string?>(StringComparer.OrdinalIgnoreCase);
        foreach (DictionaryEntry item in Environment.GetEnvironmentVariables())
        {
            string name = (string)item.Key;
            // Developer 셸에서 돌려도 새 셸의 값과 견준다.
            if (!NativeEnvironment.WindowsKeyedVariables.Contains(name, StringComparer.OrdinalIgnoreCase) && !name.Contains("VSCMD", StringComparison.OrdinalIgnoreCase) &&
                !name.Equals("VCVARS_USER_VERSION", StringComparison.OrdinalIgnoreCase))
            {
                environment[name] = (string?)item.Value;
            }
        }

        string installation = await NativeEnvironment.FindVisualStudioAsync(environment, CancellationToken.None);
        IReadOnlyDictionary<string, string> built = WindowsBuildEnvironment.Create(installation, null, WindowsBuildEnvironment.ReadRegistry).Variables;
        // 그 스크립트의 확장(vcpkg-init.cmd)은 작업 폴더에 파일을 만들었다 지운다.
        using var folder = new ProbeDirectory();
        ProcessResult result = await ProcessRunner.RunAsync(new ProcessSpec("cmd.exe",
            ["/d", "/u", "/c", "call", Path.Combine(installation, "Common7", "Tools", "VsDevCmd.bat"), "-no_logo", "-arch=x64", "-host_arch=x64", ">nul", "&&", "set"],
            folder.Path, environment, Timeout: ScriptLimit, StandardOutputEncoding: Encoding.Unicode, StandardErrorEncoding: Encoding.Unicode,
            Purpose: "running VsDevCmd.bat"));
        Check(result.ExitCode == 0, "VsDevCmd.bat: " + result.StdErr);
        var expected = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string line in result.StdOut.Split('\n'))
        {
            int separator = line.IndexOf('=', StringComparison.Ordinal);
            if (separator > 0)
            {
                expected[line[..separator]] = line[(separator + 1)..].TrimEnd('\r');
            }
        }

        foreach ((string name, string value) in built)
        {
            Check(expected.GetValueOrDefault(name) == value, $"{name}: VsDevCmd.bat={expected.GetValueOrDefault(name) ?? "(not set)"}; built={value}");
        }

        pass("the Visual Studio environment equals VsDevCmd.bat");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
