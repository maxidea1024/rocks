using Rocks.Build.Rules;

// Bots that load a game server. Use Development (-O2) or higher so the bots do not become the slow side:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=NetBot -p:Configuration=Development
public sealed class NetBotTarget : TargetRules
{
    public override string Name => "NetBot";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["NetBot"];
}
