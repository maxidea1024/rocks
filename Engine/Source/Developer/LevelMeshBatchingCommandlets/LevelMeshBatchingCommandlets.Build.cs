using Rocks.Build;
using Rocks.Build.Rules;

// The command of level mesh batching for the command-line tool (Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md section 16.43.8, stage PF9c2):
// level-mesh-batch batches the static meshes of a level into a prefab without the editor. Developer module: the RocksCommandlet program
// registers the command, and EngineTests calls it in process.
public sealed class LevelMeshBatchingCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LevelMeshBatchingCommandlets";

    // AssetCommandlets: the asset command context, session and output helpers.
    protected override string[] PublicDependencies => ["AssetCommandlets"];

    // LevelMeshBatching: the batching itself. Prefab: the asset type of a new batch. Ai, EnginePlume and ScriptWorld: types a level can contain
    // that no asset type module brings in; a level with unknown types is not batched.
    protected override string[] PrivateDependencies => ["Ai", "EnginePlume", "LevelMeshBatching", "Prefab", "ScriptWorld"];
}
