using System.Globalization;
using Rocks.Build;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// <c>clear-compile-store</c> 명령이다. 작업 사본들이 함께 쓰는 컴파일 결과 저장소를 비운다(Docs/Design/BuildReuse 3.6.3절). 저장소의 결과가 잘못됐다고
/// 의심될 때 쓴다. 자리는 빌드와 같은 규칙으로 고른다(<c>ROCKS_COMPILE_STORE_DIR</c>, 없으면 메인 작업 사본의 <c>out/CompileStore</c>).
/// 이미 받은 출력은 그대로다. 그것까지 다시 만들려면 <c>ROCKS_INCLUDE_CHECK=shadow</c>로 한 번 짓는다.
/// 사용 예: <c>dotnet out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll clear-compile-store --root .</c>
/// </summary>
internal static class ClearCompileStoreCommand
{
    /// <summary>명령 이름이다.</summary>
    public const string Name = "clear-compile-store";

    public static int Run(IReadOnlyDictionary<string, string> options)
    {
        string root = Path.GetFullPath(options.GetValueOrDefault("root", Directory.GetCurrentDirectory()));
        CompileStoreSettings settings = CompileStoreSettings.FromEnvironment(root, "on")!;
        if (!PathProbe.IsDirectory(settings.Directory))
        {
            Console.WriteLine($"{Name}: there is no store at {settings.Directory}");
            return 0;
        }

        if (settings.Clear() is not var (freed, left))
        {
            Console.Error.WriteLine($"{Name}: another build is cleaning {settings.Directory}; nothing was removed, try again");
            return 1;
        }

        Console.WriteLine(string.Create(CultureInfo.InvariantCulture, $"{Name}: removed {freed / 1048576.0:0.0} MiB from {settings.Directory}"));
        if (left != 0)
        {
            Console.Error.WriteLine($"{Name}: {left} files are in use and were kept; run it again when no build is running");
            return 1;
        }

        return 0;
    }
}
