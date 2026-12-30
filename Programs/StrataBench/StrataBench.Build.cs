using Rocks.Build;
using Rocks.Build.Rules;

// Structural edit cost measurement executable (Docs/Design/RocksStrata/17-StructuralChanges.ko.md section 17.11 ST4c3d). Not part of the
// product runtime. Measures recorded actor delete, undo and redo in a large edit world, and the parts they are made of.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=StrataBench -p:Configuration=Development`.
public sealed class StrataBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "StrataBench",
        ModuleDirectory = "Programs/StrataBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/StrataBench/Private"),
        PublicDependencies = ["Launch", "World", "EditorBackend", "ObjectSerialization"]
    };
}
