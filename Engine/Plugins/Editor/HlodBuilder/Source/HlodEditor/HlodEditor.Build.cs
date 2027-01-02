using Rocks.Build;
using Rocks.Build.Rules;

// The editor side of the HLOD bake (Docs/Design/Hlod section 3.7): the command bake-hlod of RocksStrata. HlodBuilder.rocksplugin loads it in
// the phase PostEngineInit, after the shell module that takes the registration.
public sealed class HlodEditor : PluginModuleRules
{
    protected override string ModuleName => "HlodEditor";

    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // AssetDatabase, EditorBackend: the project, its write lock and the open level. EditorFramework, EditorShellApi: the command and its host.
    // HlodBuild, HlodBuildInterface: the bake, its builders and source converters. Hlod, WorldStreamingEditor: the names of wrong layers and
    // grids. LevelAssets: the type of a level. LevelAssetsEditor: the lock against other bakes of the level. Localization, Progress: the progress output. ModuleLoader: the
    // module entry. ObjectRuntime, World: the level in memory. PlatformBase: the folder of an unfinished bake and the clock. TargetProfiles:
    // the host profile the meshes are measured with.
    protected override string[] PrivateDependencies => ["AssetDatabase", "EditorBackend", "EditorFramework", "EditorShellApi", "Hlod", "HlodBuild",
        "HlodBuildInterface", "LevelAssets", "LevelAssetsEditor", "Localization", "ModuleLoader", "ObjectRuntime", "PlatformBase", "Progress", "TargetProfiles",
        "World", "WorldStreamingEditor"];
}
