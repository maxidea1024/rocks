using Rocks.Build;
using Rocks.Build.Rules;

// Product asset cook processors (Docs/Design/MeshAnimationAssets section 13.1 item 1, Docs/Design/RocksStrata section 39 STD212): one
// processor set for the texture, mesh, physics asset, animation, sound, wave table, curve table, Plume system, level, prefab and material cook, shared by
// the command-line tool (asset-cook) and the editor asset source host so that both cook with the same processors. The baked lighting
// data processor (StaticLightingCook — Docs/Design/Ignis section 14.6.9) strips the lightmap textures a target profile does not use. The set also registers the
// derived asset generator of the terrain material combinations (TerrainMaterial — Docs/Design/Terrain section 14.5.1) and adds the terrain
// component data cookers to the level processor (TerrainTools — Docs/Design/Terrain section 9.7.5) and the terrain grass type processor (section 6.8.2). MeshComponentCook adds the bent collision of the spline
// meshes to the level processor (Docs/Design/EngineRuntime section 46.6). The process-wide material
// shader bundle binding stays with the command-line tool, which runs the shader library cook stage.
public sealed class ProductCookProcessors : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductCookProcessors";

    // The processor set members and the cook processor table in the public header.
    protected override string[] PublicDependencies =>
        ["Core", "AssetCooker", "AnimationTools", "AudioTools", "CurveAssetTools", "LevelAssetsEditor", "MaterialCook", "MeshComponentCook", "MeshTools", "PlumeCook",
            "PrefabEditor", "SoundGraphTools", "StaticLightingCook", "TerrainMaterial", "TerrainTools", "TextureTools", "UiAssetTools"];
}
