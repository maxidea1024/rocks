using Rocks.Build.Rules;

public sealed class GltfImporter : PluginModuleRules
{
    protected override string ModuleName => "GltfImporter";

    protected override string[] PublicDependencies => ["AssetDatabase"];

    protected override string[] PrivateDependencies => ["MaterialCook", "TextureTools", "MeshTools", "Mesh", "Cgltf"];
}
