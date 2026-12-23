using Rocks.Build.Rules;

public sealed class UsdImporter : PluginModuleRules
{
    protected override string ModuleName => "UsdImporter";

    protected override string[] PublicDependencies => ["AssetDatabase"];

    protected override string[] PrivateDependencies => ["ModuleLoader", "MaterialCook", "TextureTools", "MeshTools", "Mesh"];
}
