using Rocks.Build.Rules;

// World streaming measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=StreamingBench -p:Configuration=Development
public sealed class StreamingBenchTarget : TargetRules
{
    public override string Name => "StreamingBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["StreamingBench"];
}
