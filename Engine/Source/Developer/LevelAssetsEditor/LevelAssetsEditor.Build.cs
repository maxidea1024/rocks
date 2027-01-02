using Rocks.Build;
using Rocks.Build.Rules;

// Level package editor tools (Docs/Design/LevelPackage sections 2.4 and 3.2): the LevelAsset type hooks (the value-graph representative
// flag that rejects object-path soft references into level packages, the Level.Objects and Level.Actors index tags), the dependency
// classification rules of the level body's soft references (other levels and LazyLoad fields never become Hard — WorldBodyEditor classifies)
// and the new level factory. The level save and open steps join here once the World save checks land. Developer module: editors,
// cookers and tool programs link it.
public sealed class LevelAssetsEditor : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LevelAssetsEditor";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LevelAssets: LevelAsset and the body encode and decode. AssetDatabase: the editor package set, the index and the hook table.
    // AssetCooker: the LevelAsset cook processor. WorldBodyEditor: the shared dependency classification and reference array replacement.
    // AssetNugget: the nugget key writer of the Sparks class cook key source (Docs/Design/LevelPackage section 3.7) and the per-row
    // component data nuggets (section 7.5).
    protected override string[] PublicDependencies => ["Core", "LevelAssets", "AssetDatabase", "AssetRuntime", "AssetCooker", "World", "WorldBodyEditor", "Navigation", "AssetNugget"];

    // ContentHashing for the deterministic entity IDs of level duplicates (DeriveGuid — Docs/Design/LevelPackage section 4.2). Navigation
    // (public — the cook processor holds the project agent fingerprints) and Config: the cook warns about level navigation data the
    // project settings would drop at runtime (Docs/Design/Navigation section 5.6 NV5b2).
    // WorldStreamingEditor: the level cook splits streamed levels into cells (Docs/Design/WorldStreaming section 3).
    // StaticLightingCook: the level cook reads the baked lighting data of a streamed level and splits it by cell (Docs/Design/Ignis section
    // 14.17.4).
    // ModuleLoader: the host service of the saved instance sources (Docs/Design/Ignis section 14.8.11).
    protected override string[] PrivateDependencies => ["ContentHashing", "Config", "ModuleLoader", "StaticLightingCook", "WorldStreamingEditor"];
}
