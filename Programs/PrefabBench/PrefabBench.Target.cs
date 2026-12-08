using Rocks.Build.Rules;

// Prefab spawn cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PrefabBench -p:Configuration=Development
public sealed class PrefabBenchTarget : TargetRules
{
    public override string Name => "PrefabBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["PrefabBench"];
}
