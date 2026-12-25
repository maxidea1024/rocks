using Rocks.Build;
using Rocks.Build.Rules;

// Node graph canvas cost measurement executable (Docs/Design/NodeGraph section 11.4.16 NG6f). Not part of the product runtime. Measures
// pan, zoom, hover, marquee, drag and single node edits of a graph canvas without a window, at several document sizes.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=GraphViewBench -p:Configuration=Development`.
public sealed class GraphViewBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "GraphViewBench",
        ModuleDirectory = "Programs/GraphViewBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/GraphViewBench/Private"),
        // The fixed width test shaper lives in the tests folder of GraphView.
        SourceGroups = [new SourceGroup("Programs/GraphViewBench/Private", "GraphView", ["Launch"])],
        PublicDependencies = ["Launch", "GraphView", "NodeGraph", "Localization", "UiCore", "UiFramework"]
    };
}
