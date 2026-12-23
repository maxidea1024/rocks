using Rocks.Build;
using Rocks.Build.Rules;

// World streaming measurement executable (Docs/Design/WorldStreaming chapter 5, WS5 measurements). Not part of the product runtime.
// Measures cell selection over large cell tables, how often cells change while a source moves back and forth across a cell border, and
// the prepare and adopt time of one cell.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=StreamingBench -p:Configuration=Development`.
public sealed class StreamingBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "StreamingBench",
        ModuleDirectory = "Programs/StreamingBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/StreamingBench/Private"),
        PublicDependencies = ["Launch", "WorldStreaming", "LevelAssets", "World"]
    };
}
