using Rocks.Build.Rules;

// Structural edit cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=StrataBench -p:Configuration=Development
public sealed class StrataBenchTarget : TargetRules
{
    public override string Name => "StrataBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // Links the Editor group module EditorBackend (recorded structural edits).
    public override bool CompileWithEditor => true;

    public override IReadOnlyList<string> Modules => ["StrataBench"];
}
