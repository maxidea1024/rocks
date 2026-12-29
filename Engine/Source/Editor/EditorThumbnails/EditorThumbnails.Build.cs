using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Asset thumbnails of the asset kinds without an editor module of their own (Docs/Design/RocksStrata section 52.4 items 12 to 15 and 17): the
// curves, the sound clips, the skeletons, the animation clips, the prefabs and the physical material masks.
// Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class EditorThumbnails : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorThumbnails";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework: the shell extensions and the thumbnail jobs.
    // AssetRuntime, ObjectRuntime, MetaSchema and Task: loading the asset. CurveAssets and Curves: the curves that are drawn. RasterCodec: the
    // image. UiCore: the texture id of the job interface. AssetDatabase, AudioAssets: the editor package that keeps the source samples of a sound
    // clip and their format. EditorViewport: the mesh thumbnail job. Animation and Mesh: the types of the skeletal kinds. Prefab, World and
    // WorldIntegration: the prefab instance on the stage and its mesh components. Collision and PhysicsAssets: the texels of a physical material mask.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "AssetRuntime", "ObjectRuntime", "MetaSchema", "Task", "CurveAssets", "Curves",
        "RasterCodec", "UiCore", "AssetDatabase", "AudioAssets", "EditorViewport", "Animation", "Mesh", "Prefab", "World", "WorldIntegration",
        "Collision", "PhysicsAssets"
    ];
}
