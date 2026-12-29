using Rocks.Build.Rules;

// Game networking load measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=NetBench -p:Configuration=Development
public sealed class NetBenchTarget : TargetRules
{
    public override string Name => "NetBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["NetBench"];
}
