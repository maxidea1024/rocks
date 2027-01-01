using Rocks.Build;
using Rocks.Build.Rules;

// Level body scale measurement executable (Docs/Design/LevelPackage section 2.6, LevelGraphLimits). Not part of the product
// runtime. Measures the level body encode, decode and adopt stages and the peak allocation at several actor counts, and
// compares the packed and tagged forms of instance arrays (Docs/Design/PackedStructArray section 8).
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=LevelBench -p:Configuration=Development`.
public sealed class LevelBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "LevelBench",
        ModuleDirectory = "Programs/LevelBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/LevelBench/Private"),
        PublicDependencies = ["Launch", "LevelAssets", "Compression", "WorldIntegration"]
    };
}
