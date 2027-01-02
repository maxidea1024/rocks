using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Skeleton drawing shared by the mesh editors and the animation editors (Docs/Design/AnimationGraph section 23.8 AG9c4): the skeleton model and
// pose read from a skinned mesh component, the bone and socket lines, the names over a viewport and the "Skeleton View" user settings.
// Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules) before the editors that use it.
public sealed class SkeletonView : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "SkeletonView";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // MetaSchema, ObjectRuntime: the generated reflection of the user settings. Animation: the bones, sockets and blend profiles of the model.
    // UiCore, UiFramework, Localization: the texts over the viewport, the commands, the Bones menu and the skeleton tree. ToolElements: the rows of a
    // transform whose numbers the bone details of the editors show, and the filter button of the skeleton tree.
    protected override string[] PublicDependencies =>
    [
        "Core", "MetaSchema", "ObjectRuntime", "Animation", "UiCore", "UiFramework", "Localization",
        "ToolElements"
    ];

    // ModuleLoader, Config: the module entry that registers the user settings. EditorFramework, RenderData: the scene view elements the lines go
    // to. EditorViewport: where a joint is on the screen. WorldIntegration, AnimationRuntime: the component and the skeleton the pose is read
    // from. Input, PlatformWindow: the default key of the Show Bones command and the clipboard of the size field.
    // AssetDatabase, AnimationGraph, Mesh, PhysicsAssets: the assets related to the asset of a window (Docs/Design/MeshEditor section 20.3 MX9i1).
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "Config", "EditorFramework", "EditorViewport", "Input", "PlatformWindow", "RenderData", "WorldIntegration",
        "AnimationRuntime", "AssetDatabase", "AnimationGraph", "Mesh", "PhysicsAssets"
    ];
}
