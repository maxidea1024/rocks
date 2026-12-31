using Rocks.Build.Rules;

// The AI agent bridge target (Docs/Design/EditorAgent/README.ko.md).
//   dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=RocksAgent
public sealed class RocksAgentTarget : TargetRules
{
    public override string Name => "RocksAgent";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["RocksAgent"];
}
