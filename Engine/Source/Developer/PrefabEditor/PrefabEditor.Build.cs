using Rocks.Build;
using Rocks.Build.Rules;

// Prefab editor tools (Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md section 11.4): the prefab save step (SavePrefab — archetype body
// encode, dependency classification, save fields and package save), the PrefabAsset asset hooks (value graph representative, body type
// tags, duplicate self reference rewrite) and the PrefabAsset cook processor (PF8 flattening and the level placement cooker). Developer module: editors, cookers and tool programs link it.
public sealed class PrefabEditor : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PrefabEditor";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Prefab: PrefabAsset and the body encode. AssetDatabase: the editor package set. AssetCooker: the PrefabAsset cook processor.
    // WorldBodyEditor: the shared dependency classification and reference array replacement. World: the edit world save checks.
    // LevelAssetsEditor: the level placement cooker interface the prefab cook processor implements (Docs/Design/Prefab/29-Pf8Cook.ko.md
    // section 16.37.3 B1) and the level duplicate placement remap registration (section 14.9).
    protected override string[] PublicDependencies => ["Core", "Prefab", "AssetDatabase", "AssetRuntime", "AssetCooker", "World", "WorldBodyEditor", "LevelAssetsEditor"];
}
