using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Editor menus of level mesh batching (Docs/Design/RocksStrata chapter 56, stage ST14), a part of the UE LevelInstanceEditor module: makes a
// mesh batch prefab from a level, updates the batches that use a level and rebuilds edited ones. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules).
public sealed class LevelMeshBatchingEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "LevelMeshBatchingEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. LevelMeshBatching: the batching itself. EditorBackend: the asset session, the placed batch actors and
    // their undo records. AssetDatabase, AssetRuntime, ObjectRuntime: the open packages and the asset index. World, LevelAssets: the batch
    // actors of the open level. Prefab: the type of a new batch. EditorShellApi, EditorFramework: finding the shell, its menus, dialogs, progress
    // window and notifications. LevelEditor: the name of the Outliner menu. Config: the shell settings the batching world reads. UiFramework,
    // UiCore, Localization: the menu entries and their texts.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "LevelMeshBatching", "EditorBackend", "AssetDatabase", "AssetRuntime", "ObjectRuntime", "World", "LevelAssets", "Prefab",
        "EditorShellApi", "EditorFramework", "LevelEditor", "Config", "UiFramework", "UiCore", "Localization"
    ];
}
