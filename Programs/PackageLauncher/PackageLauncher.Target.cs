using Rocks.Build.Rules;

// The small executable at the top of a packaged demo (Docs/Design/PackageLauncher.ko.md). Packages ship the Release build:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PackageLauncher -p:Configuration=Release
public sealed class PackageLauncherTarget : TargetRules
{
    public override string Name => "PackageLauncher";

    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["PackageLauncher"];
}
