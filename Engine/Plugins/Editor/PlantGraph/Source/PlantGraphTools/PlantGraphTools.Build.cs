using Rocks.Build;
using Rocks.Build.Rules;

// Plant graph tools (Docs/Design/Foliage chapter 15): the plant skeleton and the operations of the graph nodes on it. Developer module: the
// editor and tool programs link it, game targets do not.
public sealed class PlantGraphTools : PluginModuleRules
{
    protected override string ModuleName => "PlantGraphTools";

    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the meshes of the nodes are read from assets. Material: the slots of a trunk mesh. PlantGraph: the settings of the nodes. NodeGraph: the domain, its node types and the document of a plan. ObjectRuntime: the settings records
    // are read through the object registry. MeshRepresentation: the triangle tree of a leaf or an obstacle. MeshSource: the mesh of an exported plant. Texture: the height maps of a trunk. Task: the scheduler the light is
    // shared with.
    protected override string[] PublicDependencies => ["AssetRuntime", "Core", "Material", "Mesh", "MeshRepresentation", "MeshSource", "NodeGraph", "ObjectRuntime", "PlantGraph", "PropertyBinding", "Task", "Texture"];

    // Cloth: the convex hull of a crown. ContentHashing: the fingerprints of the cached results. DeterministicMath: the directions of the light rays and the rings of a trunk mesh. ObjectSerialization: reading
    // the settings records.
    protected override string[] PrivateDependencies => ["Cloth", "ContentHashing", "DeterministicMath", "ObjectSerialization"];
}
