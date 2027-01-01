using Rocks.Build;
using Rocks.Build.Rules;

// Foliage tools (Docs/Design/Foliage chapter 8): the editor and cook side of the Foliage plugin. The cook processor of the foliage
// types and the cooker of the instances of a level. Games carry only cooked data, so none of this is in the runtime Foliage module.
public sealed class FoliageTools : PluginModuleRules
{
    protected override string ModuleName => "FoliageTools";

    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base class. Curves: the growth curve of a procedural plan. LevelAssetsEditor: the component data cooker interface. ObjectRuntime and World: the
    // cell lookup finds and spawns cell actors. Terrain: the areas whose ground changed under the plants.
    protected override string[] PublicDependencies => ["Core", "AssetCooker", "Curves", "Foliage", "LevelAssetsEditor", "ObjectRuntime", "Terrain", "World"];

    // AssetDatabase: the index entry a processor reads. AssetNugget: the key writer of the level rows. AssetRuntime: the codes of the
    // cook warnings and the hook table. Collision: which foliage types a dedicated server leaves out, and which components block the search
    // for a surface. DeterministicMath: the logarithm of the procedural random numbers. EngineAssets, Mesh and MeshRepresentation: the vertex colors at the point a trace hits. Material: the blend mode of a
    // surface. MeshTools: the size of the mesh of a foliage type. ModuleLoader: the module object. ProceduralMesh and
    // WorldIntegration: the components foliage grows on. ProductCookProcessors: the registry of the cook processors of plugins.
    // TargetProfiles: the profile argument of the dependency rule. Task: the workers that grow a procedural forest.
    protected override string[] PrivateDependencies => ["AssetDatabase", "AssetNugget", "AssetRuntime", "Collision", "DeterministicMath", "EngineAssets", "Material", "Mesh", "MeshRepresentation", "MeshTools", "ModuleLoader", "ProceduralMesh", "ProductCookProcessors", "TargetProfiles", "Task", "WorldIntegration"];
}
