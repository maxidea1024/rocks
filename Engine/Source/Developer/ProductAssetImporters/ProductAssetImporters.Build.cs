using Rocks.Build;
using Rocks.Build.Rules;

// Product asset importers (Docs/Design/RocksStrata section 23 STD50): one registration for the texture, sound clip, impulse response,
// curve asset, font file, material source, Plume script source and basic shape source importers, shared by the command-line tool and the editor shell
// so that both import files the same way. The Unreal exchange importers are a plugin (Docs/Design/BuildTargets BD39 - engine modules never
// depend on plugins), so the command-line host adds them itself.
public sealed class ProductAssetImporters : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ProductAssetImporters";

    // The importer set members and the importer table in the public header.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase", "TextureTools", "AudioTools", "CurveAssetTools", "FontTools", "MaterialCook", "PlumeCook", "MeshTools"];
}
