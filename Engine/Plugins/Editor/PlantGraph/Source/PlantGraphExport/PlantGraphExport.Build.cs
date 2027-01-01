using Rocks.Build;
using Rocks.Build.Rules;

// Writing plants to mesh assets (Docs/Design/Foliage chapter 19). Developer module: the editor, the commandlet and the tests link it. It is apart from
// PlantGraphTools so that growing and previewing a plant does not need the asset database.
public sealed class PlantGraphExport : PluginModuleRules
{
    protected override string ModuleName => "PlantGraphExport";

    protected override UnityMode Unity => UnityMode.On;

    // AssetDatabase: the packages the assets are written to. PlantGraphTools: the draft that is written. Texture: the height maps of a trunk.
    protected override string[] PublicDependencies => ["AssetDatabase", "AssetRuntime", "Core", "ObjectRuntime", "PlantGraph", "PlantGraphTools", "Texture"];

    // AssetCommandlets: the session of the plant-export command. AssetCooker, MaterialCook and MaterialSchema: the texture parameters of the material that gets a baked
    // bark sheet. DeterministicMath: the gamma of its source textures. MeshTools: the mesh import services. TextureTools: decoding height maps.
    protected override string[] PrivateDependencies => ["Animation", "AnimationTools", "AssetCommandlets", "AssetCooker", "ContentHashing", "DeterministicMath", "Material", "MaterialCook", "MaterialSchema", "Mesh", "MeshSource", "MeshTools", "PhysicsAssets", "TextureTools"];
}
