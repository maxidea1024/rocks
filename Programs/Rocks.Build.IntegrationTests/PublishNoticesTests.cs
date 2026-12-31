using Rocks.Build.Cli;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

// 서드파티 고지 파일을 언제 만드는지 보는 시험이다(Docs/Design/Font/15-Ft7Design.ko.md 15.8절): 실행 파일이 있는 제품 타깃에만 만들고, 타깃이 닿는
// 모듈만 넘기고, 고지할 것이 없어지면 앞 빌드의 파일을 지운다. 내용은 Rocks.ToolTests의 ThirdPartyNotices.*가 본다.
internal static class PublishNoticesTests
{
    public static void Run()
    {
        string output = Directory.CreateTempSubdirectory("rocks-notices-").FullName;
        try
        {
            string file = Path.Combine(output, "bin", ThirdPartyNotices.FileName);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            NativeModuleInput[] modules =
            [
                new() { Name = "Fake" },
                new() { Name = "Unused" },
                new() { Name = "Library", PrivateDependencies = ["Fake"] },
                new() { Name = "Game", Kind = NativeModuleKind.Executable, PublicDependencies = ["Library"] }
            ];

            foreach (TargetType type in Enum.GetValues<TargetType>())
            {
                File.Delete(file);
                IReadOnlyCollection<string> linked = [];
                string? path = InstalledSdk.PublishNotices(type, output, modules, ["Game"], names =>
                {
                    linked = names;
                    return "notice"u8.ToArray();
                });
                bool product = type is TargetType.Game or TargetType.Client or TargetType.Server;
                Require(path == (product ? file : null) && File.Exists(file) == product, $"{type}: wrong notice file: {path}");
                Require(!product || linked.Order(StringComparer.Ordinal).SequenceEqual(["Fake", "Game", "Library"]),
                    $"{type}: wrong linked modules: {string.Join(", ", linked)}");
            }

            // 라이브러리만 만드는 빌드(SDK 내보내기의 모듈 빌드)는 제품이 아니다.
            Require(InstalledSdk.PublishNotices(TargetType.Game, output, modules, ["Library"], _ => "notice"u8.ToArray()) is null,
                "a library build wrote notices");

            File.WriteAllText(file, "stale");
            Require(InstalledSdk.PublishNotices(TargetType.Game, output, modules, ["Game"], _ => null) is null && !File.Exists(file),
                "the stale notice file stayed");
            Console.WriteLine("PASS third-party notices: product targets, linked modules and stale files");
        }
        finally
        {
            Directory.Delete(output, recursive: true);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
