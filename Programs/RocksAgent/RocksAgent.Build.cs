using Rocks.Build;
using Rocks.Build.Rules;

// The bridge between an AI agent and the running editor (Docs/Design/EditorAgent/README.ko.md): `RocksAgent [--process <id>]` is the MCP server
// command an agent starts. It copies lines between the standard streams and the local channel of the EditorAgent plugin and knows nothing about
// their meaning.
public sealed class RocksAgentProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "RocksAgent",
        ModuleDirectory = "Programs/RocksAgent",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/RocksAgent/Private"),
        PublicDependencies = ["Launch", "Core"]
    };
}
