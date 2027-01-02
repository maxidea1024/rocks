using Rocks.Build;
using Rocks.Build.Rules;

// The HLOD bake (Docs/Design/Hlod chapters 3 and 4): reads the sources of the streaming cells of a saved level, builds their stand-ins and
// publishes them. Games carry only the baked assets, so none of this is in the runtime Hlod module.
public sealed class HlodBuild : PluginModuleRules
{
    protected override string ModuleName => "HlodBuild";

    protected override UnityMode Unity => UnityMode.On;

    // AssetDatabase, LevelAssets: the published data and its packages. PrefabEditor: the world of the HLOD level. WorldStreamingEditor: the cells of the baked stages. Hlod: the layer kinds and settings. HlodBuildInterface: the contract of source converters. LevelAssetsEditor: reading the size of assets that are not loaded. LevelMeshBatching: the record
    // of the draw settings that decides which meshes share a batch.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase", "Hlod", "HlodBuildInterface", "LevelAssets", "LevelAssetsEditor", "LevelMeshBatching", "ObjectRuntime", "PrefabEditor", "World", "WorldStreamingEditor"];

    // AssetCooker, MeshTools: the LOD screen sizes of a mesh as the cook builds them. Material, Mesh: the material slots of a mesh asset. ContentHashing: level instances embedded in the cells. EngineAssets: how many material slots a component loads. ModuleLoader: the module object. AssetNugget, ObjectSerialization, Serialization, TargetProfiles: the key that decides whether to bake again. WorldIntegration: the mesh components.
    protected override string[] PrivateDependencies => ["AssetCooker", "AssetNugget", "ContentHashing", "EngineAssets", "Material", "Mesh", "MeshTools", "ModuleLoader", "ObjectSerialization", "Serialization", "TargetProfiles", "WorldIntegration"];
}
