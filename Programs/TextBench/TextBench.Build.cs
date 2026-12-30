using Rocks.Build;
using Rocks.Build.Rules;

// Text and code literal (Loc) cost benchmark (Docs/Design/Localization section 4.4, stage LZ1b). Not part of the product runtime.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=TextBench -p:Configuration=Release`.
public sealed class TextBenchProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "TextBench",
        ModuleDirectory = "Programs/TextBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/TextBench/Private"),
        PublicDependencies = ["Launch", "Core", "Localization"]
    };
}
