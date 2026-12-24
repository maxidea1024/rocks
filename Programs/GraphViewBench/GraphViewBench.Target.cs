using Rocks.Build.Rules;

// Node graph canvas cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=GraphViewBench -p:Configuration=Development
public sealed class GraphViewBenchTarget : TargetRules
{
    public override string Name => "GraphViewBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Links the Editor group module GraphView.
    public override bool CompileWithEditor => true;

    public override IReadOnlyList<string> Modules => ["GraphViewBench"];
}
