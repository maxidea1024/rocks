using Rocks.Build;
using Rocks.Build.Rules;

// Product asset type hooks (Docs/Design/RocksStrata section 22 STD42, Docs/Design/MeshAnimationAssets 13.1): one registration for the
// texture, animation, mesh, color curve atlas, material, sound graph, level and prefab type hooks, shared by the command-line tool and
// the editor shell so that both open, edit and duplicate packages with the same hooks. Developer module: the hook modules depend on the
// cooker.
public sealed class ProductAssetHooks : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductAssetHooks";

    // AssetRuntime: the type hook table in the public signature.
    protected override string[] PublicDependencies => ["Core", "AssetRuntime"];

    // The modules that define the hooks. Terrain and PlumeSchema define no hook yet: they are linked so that every host of the asset type
    // module list (AssetTypeSession AssetTypeModules — the command-line tool, the editor shell and the Sandbox editor asset source) links
    // the terrain asset types and the Plume graph record and asset types (Docs/Design/Plume/06-ScriptGraphAndCompile/
    // 06.12.13-BasicModules.ko.md PU4f1a).
    protected override string[] PrivateDependencies =>
        ["AnimationTools", "AudioAssets", "CurveAtlasTools", "LevelAssetsEditor", "Material", "MeshTools", "PrefabEditor", "SoundGraph", "Terrain", "PlumeSchema", "TextureTools"];
}
