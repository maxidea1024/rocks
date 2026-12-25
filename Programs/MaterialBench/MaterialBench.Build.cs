using Rocks.Build;
using Rocks.Build.Rules;

// Material translation cost measurement executable (Docs/Design/MaterialEditor section 11.5, ME5a). Not part of the product runtime.
// Measures what the material editor does after every edit: translating the graph and writing the shader source text.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=MaterialBench -p:Configuration=Development`.
public sealed class MaterialBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "MaterialBench",
        ModuleDirectory = "Programs/MaterialBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/MaterialBench/Private"),
        PublicDependencies = ["Launch", "MaterialCook", "MaterialCompiler", "MaterialSchema", "NodeGraph"]
    };
}
