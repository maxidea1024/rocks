using Rocks.Build;
using Rocks.Build.Rules;

// Terrain edit cost measurement executable (Docs/Design/Terrain section 12.5, stage TN1f). Not part of the product runtime.
// Measures one brush application (combined read, write, merge of the touched components), the whole terrain merge, the
// weightmap channel layout of a 256 x 256 component batch, the height query ray cast, and the size and load time of the
// cooked terrain textures (Compression: the level bulk around each cooked row).
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=TerrainBench -p:Configuration=Development`.
public sealed class TerrainBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "TerrainBench",
        ModuleDirectory = "Programs/TerrainBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/TerrainBench/Private"),
        PublicDependencies = ["Compression", "Launch", "Terrain", "TerrainTools"]
    };
}
