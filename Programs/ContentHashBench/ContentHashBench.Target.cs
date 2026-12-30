using Rocks.Build.Rules;

// Content hash throughput benchmark target (Docs/Design/ContentHash.ko.md CH-B1). Measure with Release:
//   dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=ContentHashBench /p:Configuration=Release
public sealed class ContentHashBenchTarget : TargetRules
{
    public override string Name => "ContentHashBench";

    // Development tool and test executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["ContentHashBench"];
}
