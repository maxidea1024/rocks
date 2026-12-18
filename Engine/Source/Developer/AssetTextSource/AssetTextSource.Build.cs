using Rocks.Build;
using Rocks.Build.Rules;

// Asset text source (Docs/Design/Localization section 7.3 "LZ5c3d2b" and "LZ5c3d2c implementation rules"): the host side of the
// text-sync asset scope. It gathers the asset texts stored in level and prefab bodies (decoded into a temporary registry) and in
// prefab override sets (expanded onto their archetype). EditorPackageTextSource is the TextSyncAssetSource that enumerates and opens
// the editor packages, and EditorPackageTextSourceSession builds it for command mode from a project folder.
// Developer module: RocksStrata links it statically, so its dependency chain must hold none of RocksStrata's dynamically loaded editor
// modules.
public sealed class AssetTextSource : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AssetTextSource";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LocalizationTools: AssetTextGatherResult, GatherAssetTexts and TextSyncAssetSource. WorldBody: WorldBodyTables in WorldBodyTextInput.
    // ObjectRuntime: the temporary registry and its access context. Prefab: PrefabArchetype, PrefabArchetypeCache and PrefabOverrideSet.
    // PrefabEditor: PrefabEditorArchetypes held by EditorPackageTextSource.
    protected override string[] PublicDependencies => ["Core", "LocalizationTools", "WorldBody", "ObjectRuntime", "Prefab", "PrefabEditor"];

    // Localization: the text allocator. ObjectSerialization: the body node table (ReadGraphNodeTable). LevelAssets: the level body
    // limits and BeginLevelBody. LevelAssetsEditor: the Sparks registry binder. World: Actor for the entity Guid node text.
    // AssetDatabase: AssetService, AssetIndex, EditorPackageSet and ProjectLayout. AssetRuntime: package bulk reads and diagnostics.
    // Projects: FindEngineDirectory and ResolveProjectArgument for EditorPackageTextSourceSession.
    protected override string[] PrivateDependencies =>
        ["Localization", "ObjectSerialization", "LevelAssets", "LevelAssetsEditor", "World", "AssetDatabase", "AssetRuntime", "Projects"];
}
