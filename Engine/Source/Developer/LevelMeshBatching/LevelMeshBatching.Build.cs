using Rocks.Build;
using Rocks.Build.Rules;

// Level mesh batching (Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md): reads the static meshes of a saved level, groups equal ones into
// InstancedStaticMeshComponents under one LevelMeshBatchActor and saves it as a prefab. Developer module: the editor and the
// level-mesh-batch commandlet link it.
public sealed class LevelMeshBatching : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LevelMeshBatching";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // PrefabEditor: the batching world (EditorLevelWorld) and SavePrefab. LevelAssetsEditor: opening levels as instances.
    // WorldIntegration: the static mesh components that are read and written.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase", "LevelAssetsEditor", "PrefabEditor", "WorldIntegration"];

    // ContentHashing: the batch node ids and the batch key (section 16.43.3).
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
