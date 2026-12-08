using Rocks.Build;
using Rocks.Build.Rules;

// Prefab spawn cost measurement executable (Docs/Design/Prefab/09-Pf3Spawn.ko.md section 12.9 PF3e, cost targets in
// section 3.9). Not part of the product runtime. Compares prefab spawn with the same number of direct SpawnActor and
// AddComponent calls, and measures the GC mark time after one million spawned objects.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PrefabBench -p:Configuration=Development`.
public sealed class PrefabBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "PrefabBench",
        ModuleDirectory = "Programs/PrefabBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/PrefabBench/Private"),
        PublicDependencies = ["Launch", "Prefab"]
    };
}
