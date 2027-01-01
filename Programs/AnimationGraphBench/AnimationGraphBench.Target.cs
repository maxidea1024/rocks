using Rocks.Build.Rules;

// Animation graph compile cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=AnimationGraphBench -p:Configuration=Development
public sealed class AnimationGraphBenchTarget : TargetRules
{
    public override string Name => "AnimationGraphBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // The animation graph document is editor data.
    public override bool CompileWithEditor => true;

    public override IReadOnlyList<string> Modules => ["AnimationGraphBench"];
}
