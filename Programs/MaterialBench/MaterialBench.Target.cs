using Rocks.Build.Rules;

// Material translation cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=MaterialBench -p:Configuration=Development
public sealed class MaterialBenchTarget : TargetRules
{
    public override string Name => "MaterialBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // The material graph is editor data.
    public override bool CompileWithEditor => true;

    public override IReadOnlyList<string> Modules => ["MaterialBench"];
}
