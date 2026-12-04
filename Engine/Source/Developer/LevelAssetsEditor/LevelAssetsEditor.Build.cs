using Rocks.Build;
using Rocks.Build.Rules;

// Level package editor tools (Docs/Design/LevelPackage sections 2.4 and 3.2): the LevelAsset type hooks (the value-graph representative
// flag that rejects object-path soft references into level packages, the Level.Objects and Level.Actors index tags), the dependency
// classification of the level body's soft references (Hard, EditorOnly, Soft — other levels and LazyLoad fields never become Hard)
// and the new level factory. The level save and open steps join here once the World save checks land. Developer module: editors,
// cookers and tool programs link it.
public sealed class LevelAssetsEditor : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LevelAssetsEditor";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LevelAssets: LevelAsset and the body encode and decode. AssetDatabase: the editor package set, the index and the hook table.
    // AssetCooker: the LevelAsset cook processor.
    protected override string[] PublicDependencies => ["Core", "LevelAssets", "AssetDatabase", "AssetRuntime", "AssetCooker", "World"];

    // ContentHashing for the deterministic entity IDs of level duplicates (DeriveGuid — Docs/Design/LevelPackage section 4.2).
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
