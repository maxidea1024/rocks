using Rocks.Build;
using Rocks.Build.Rules;

// Product asset type hooks (Docs/Design/RocksStrata section 22 STD42, Docs/Design/MeshAnimationAssets 13.1): one registration for the
// texture, animation, mesh, color curve atlas, material, sound graph, level, prefab and baked lighting data type hooks, shared by the command-line tool and
// the editor shell so that both open, edit and duplicate packages with the same hooks. Developer module: the hook modules depend on the
// cooker.
public sealed class ProductAssetHooks : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductAssetHooks";

    // AssetRuntime: the type hook table in the public signature.
    protected override string[] PublicDependencies => ["Core", "AssetRuntime"];

    // The modules that define the hooks. TerrainTools defines the terrain hooks (level tags and the paint layer name
    // tag of layer info assets — Docs/Design/Terrain 8.10.4), MeshComponentCook the spline mesh tags (Docs/Design/Renderer 56.8) and PlumeSchema the Plume call Build dependencies (Plume 8.22.12 PU5h3b2). Terrain
    // defines no hook itself: Terrain and PlumeSchema are linked so that every host of the asset type
    // module list (AssetTypeSession AssetTypeModules — the command-line tool, the editor shell and the Sandbox editor asset source) links
    // the terrain asset types and the Plume graph record and asset types (Docs/Design/Plume/06-ScriptGraphAndCompile/
    // 06.12.13-BasicModules.ko.md PU4f1a). InputActions, UiScreens and UiWorld are asset type modules too (input action and context
    // assets, input icon sets, screen and game screen widgets — Docs/Design/UiToolkit/51-Ut5Completion/51.07-Ug3Design.ko.md UG3c4a): linked
    // here for the same reason. TerrainMaterial is one too (the terrain material nodes and their property types — Docs/Design/Terrain 14.6.3).
    // SubtitleUi: the subtitle widget class that subtitle WidgetAssets name as their controller (Docs/Design/AudioSystem
    // section 3.59.4).
    protected override string[] PrivateDependencies =>
        ["AnimationTools", "AudioAssets", "CurveAtlasTools", "LevelAssetsEditor", "Material", "MeshComponentCook", "MeshTools", "PrefabEditor", "SoundGraph", "StaticLightingCook", "Terrain", "TerrainMaterial", "TerrainTools", "PlumeSchema", "TextureTools",
            "InputActions", "UiScreens", "UiWorld", "SubtitleUi"];
}
