using Rocks.Build;
using Rocks.Build.Rules;

// Animation graph compile cost measurement executable (Docs/Design/AnimationGraph section 21.4). Not part of the product runtime.
// Measures what the animation graph editor does after every edit: compiling the document to a program with its source map.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=AnimationGraphBench -p:Configuration=Development`.
public sealed class AnimationGraphBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "AnimationGraphBench",
        ModuleDirectory = "Programs/AnimationGraphBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/AnimationGraphBench/Private"),
        PublicDependencies = ["Launch", "AnimationGraph", "AnimationGraphTools", "NodeGraph"]
    };
}
