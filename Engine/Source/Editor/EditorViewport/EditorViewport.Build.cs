using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata reusable viewport (Docs/Design/RocksStrata section 37 STD189, UE SEditorViewport and FEditorViewportClient): the viewport UI element
// that draws a shell scene render target, the editor camera value, the UE camera navigation (perspective drags, orbit, flight, orthographic pan and
// zoom, wheel), the view fill, the Frame Selected framing, the "EditorViewport" command set (section 37.12 item 3) and the floor grid and axis
// indicator (section 37.14), the shared viewport tool bar, and the asset preview scene, viewport and settings tab (section 48, Docs/Design/MeshEditor section 13.7). The level viewport (LevelEditor) and the asset editor previews reuse it. Loaded at run time by the RocksStrata host
// (DynamicModules) as a LevelEditor dependency.
public sealed class EditorViewport : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorViewport";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the camera and navigation values (Core math), navigation keys and mouse buttons (Input), the filled view and view modes (RenderData)
    // and its output handle (RenderBase), the viewport element and the command chords (UiCore, UiFramework), and the command text (Localization).
    // EditorFramework: the preview viewport is a scene view provider, and the preview scene uses the preview World service (section 48.4).
    // World: the preview scene owns a World. ObjectRuntime and MetaSchema: the preview user settings (their generated Settings reflection).
    protected override string[] PublicDependencies =>
    [
        "Core", "Input", "RenderData", "RenderBase", "UiCore", "UiFramework", "Localization", "EditorFramework", "World", "ObjectRuntime",
        "MetaSchema"
    ];

    // EditorShellApi and ModuleLoader: the module start context that finds the shell (section 37.12 item 3). Config: the preview user settings
    // (section 48.3 STD309). ToolElements and PlatformWindow: the viewport tool bar, its number boxes (clipboard) and the remote session check.
    // WorldIntegration: the static mesh components of the preview sky and floor (section 48.4 item 3).
    // Mesh, Material and MaterialSchema: the mesh and material thumbnails (section 52.4 items 3 and 7). Animation and AnimationRuntime: the pose
    // and the bones of the skeleton and animation thumbnails (section 52.4 item 14).
    // EnginePlume: the viewports share their camera with the effects of a World without a player camera (section 37.21).
    // SettingsEditor, EditorBackend and Inspector: the preview scene settings tab edits the user settings through the settings screen session
    // (Docs/Design/MeshEditor section 13.7).
    protected override string[] PrivateDependencies =>
    [
        "EditorShellApi", "ModuleLoader", "Config", "ToolElements", "PlatformWindow", "WorldIntegration", "Mesh", "Material", "MaterialSchema",
        "Animation", "AnimationRuntime", "EnginePlume", "SettingsEditor", "EditorBackend", "Inspector"
    ];
}
