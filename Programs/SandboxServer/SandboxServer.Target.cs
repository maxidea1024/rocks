using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Dedicated server sample. Build and run on Windows:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=SandboxServer
//   SandboxServer --frames 120
public sealed class SandboxServerTarget : TargetRules
{
    public override string Name => "SandboxServer";

    public override TargetType Type => TargetType.Server;

    public override IReadOnlyList<string> Modules => ["SandboxServer"];

    // Engine headers must also compile without client code.
    public override bool CheckPublicHeaders => true;
}
