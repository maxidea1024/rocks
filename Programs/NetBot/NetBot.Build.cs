using Rocks.Build;
using Rocks.Build.Rules;

// Joins many bots without a World to a running game server to load it (Docs/Design/GameNetworking section 7.58, stage NW9g2). Not part of the product
// runtime. The NetBotTool module does the work; this executable writes to the standard output and listens for the request to stop.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=NetBot -p:Configuration=Development`.
public sealed class NetBotProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "NetBot",
        ModuleDirectory = "Programs/NetBot",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/NetBot/Private"),
        PublicDependencies = ["Launch", "NetBotTool"]
    };
}
