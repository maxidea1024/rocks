using Rocks.Build.Rules;

// Level body scale measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=LevelBench -p:Configuration=Development
public sealed class LevelBenchTarget : TargetRules
{
    public override string Name => "LevelBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["LevelBench"];
}
