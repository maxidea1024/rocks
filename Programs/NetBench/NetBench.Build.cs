using Rocks.Build;
using Rocks.Build.Rules;

// Game networking load measurement executable (Docs/Design/GameNetworking section 7.34, stage NW9a). Not part of the product runtime. Runs the load scenes of the
// NetLoad module and prints the length of each network stage, memory and traffic as a table or as JSON lines.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=NetBench -p:Configuration=Development`.
public sealed class NetBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "NetBench",
        ModuleDirectory = "Programs/NetBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/NetBench/Private"),
        PublicDependencies = ["Launch", "NetLoad"]
    };
}
