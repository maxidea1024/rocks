using Rocks.Build.Rules;

// Text and code literal (Loc) cost benchmark target. Measure with a Release build:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=TextBench -p:Configuration=Release
public sealed class TextBenchTarget : TargetRules
{
    public override string Name => "TextBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["TextBench"];
}
