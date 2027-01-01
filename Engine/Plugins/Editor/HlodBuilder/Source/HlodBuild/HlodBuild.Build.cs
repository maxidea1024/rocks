using Rocks.Build;
using Rocks.Build.Rules;

// The HLOD bake (Docs/Design/Hlod chapters 3 and 4): reads the sources of the streaming cells of a saved level, builds their stand-ins and
// publishes them. Games carry only the baked assets, so none of this is in the runtime Hlod module.
public sealed class HlodBuild : PluginModuleRules
{
    protected override string ModuleName => "HlodBuild";

    protected override UnityMode Unity => UnityMode.On;

    // HlodBuildInterface: the contract of source converters. LevelAssetsEditor: reading the size of assets that are not loaded. LevelMeshBatching: the record
    // of the draw settings that decides which meshes share a batch.
    protected override string[] PublicDependencies => ["Core", "HlodBuildInterface", "LevelAssetsEditor", "LevelMeshBatching", "ObjectRuntime", "World"];

    // AssetDatabase, Material, Mesh: the material slots of a mesh asset. ContentHashing, LevelAssets: level instances embedded in the cells. Hlod: the layer settings of the instances builder. ModuleLoader: the module object. AssetNugget, ObjectSerialization, Serialization, TargetProfiles: the key that decides whether to bake again. WorldIntegration: the mesh components.
    protected override string[] PrivateDependencies => ["AssetDatabase", "AssetNugget", "ContentHashing", "Hlod", "LevelAssets", "Material", "Mesh", "ModuleLoader", "ObjectSerialization", "Serialization", "TargetProfiles", "WorldIntegration"];
}
