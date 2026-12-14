using Rocks.Build.Rules;

// Editor asset package source (Docs/Design/AssetSystem section 22, SP-AS5): cooks the requested editor packages on demand into
// Saved/EditorCooked/<profile> and hands the cooked entries to each AssetManager through a preparer client.
// Developer module: editor only (games read cooked data). AssetCooker: cook targets, keys, processors and the publisher.
// AssetDatabase: index, editor packages and the database lock. AssetRuntime: the preparer interface and the cooked manifest.
// AssetNugget: the nugget cache. TargetProfiles: the host profile the source profile is made from.
public sealed class EditorAssetSource : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "EditorAssetSource";

    protected override string[] PublicDependencies => ["AssetRuntime", "AssetDatabase", "AssetCooker", "AssetNugget", "TargetProfiles"];
}
