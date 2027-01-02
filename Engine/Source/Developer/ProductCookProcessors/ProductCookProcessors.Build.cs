using Rocks.Build;
using Rocks.Build.Rules;

// Product asset cook processors (Docs/Design/MeshAnimationAssets section 13.1 item 1, Docs/Design/RocksStrata section 39 STD212): one
// processor set for the texture, mesh, physics asset, animation, animation graph, sound, wave table, curve table, font, Plume system, level, prefab and material cook, shared by
// the command-line tool (asset-cook) and the editor asset source host so that both cook with the same processors. The baked lighting
// data processor (StaticLightingCook — Docs/Design/Ignis section 14.6.9) strips the lightmap textures a target profile does not use, and the game
// feature data processor (GameFeaturesCook — Docs/Design/ModularGameplay section 6.3) stops the cook of a feature that cannot turn on. The
// ability effect processor (AbilitiesCook — Docs/Design/Abilities section 3.6) stops the cook of an effect that cannot be applied; the set builds the tag
// dictionary it checks with from the tag sources of the project. The set also registers the derived asset generator of the terrain
// material combinations (TerrainMaterial — Docs/Design/Terrain section 14.5.1) and adds the terrain component data cookers to the level processor
// (TerrainTools — Docs/Design/Terrain section 9.7.5) and the terrain grass type processor (section 6.8.2). MeshComponentCook adds the bent collision
// of the spline meshes to the level processor (Docs/Design/EngineRuntime section 46.6). The process-wide material
// shader bundle binding stays with the command-line tool, which runs the shader library cook stage. Plugins add their own processors
// through the registry the module offers as a host service (Docs/Design/BuildTargets section 3.13).
public sealed class ProductCookProcessors : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductCookProcessors";

    // The processor set members and the cook processor table in the public header.
    protected override string[] PublicDependencies =>
        ["Core", "AbilitiesCook", "AssetCooker", "AssetDatabase", "AnimationGraphTools", "AnimationTools", "AudioTools", "ControlRigTools", "CurveAssetTools", "FontTools", "GameFeaturesCook", "LevelAssetsEditor", "MaterialCook", "MeshComponentCook", "MeshTools", "PlumeCook",
            "PrefabEditor", "SoundGraphTools", "StaticLightingCook", "Tags", "TerrainMaterial", "TerrainTools", "TextureTools", "UiAssetTools"];

    // Hlod: the layer asset, which only the HLOD bake reads (Docs/Design/Hlod section 5.5). ModuleLoader: the host service of the plugin processors. Projects: the plugin set of the project. SparksDictionaryExport: the order of the Config folders the tag
    // dictionary of a project is built from, shared with the editor shell.
    protected override string[] PrivateDependencies => ["Hlod", "ModuleLoader", "Projects", "SparksDictionaryExport"];
}
