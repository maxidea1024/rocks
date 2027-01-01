using Rocks.Build;
using Rocks.Build.Rules;

// World streaming measurement executable (Docs/Design/WorldStreaming chapter 5, WS5 measurements). Not part of the product runtime.
// Measures cell selection over large cell tables, how often cells change while a source moves back and forth across a cell border,
// the prepare and adopt time of one cell, the time to attach and detach the navigation tiles of a cell (Docs/Design/Navigation 8.6), and
// the time to build and update a navmesh with many mesh instances (Docs/Design/Navigation chapter 13).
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
        PublicDependencies = ["Launch", "WorldStreaming", "LevelAssets", "Mesh", "Navigation", "World", "WorldIntegration", "ObjectSerialization", "Task"]
    };
}
