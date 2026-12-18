using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata reusable viewport (Docs/Design/RocksStrata section 37 STD189, UE SEditorViewport and FEditorViewportClient): the viewport UI element
// that draws a shell scene render target, the editor camera value, the UE camera navigation (perspective drags, orbit, flight, orthographic pan and
// zoom, wheel), the view fill, the Frame Selected framing, the "EditorViewport" command set (section 37.12 item 3) and the floor grid and axis
// indicator (section 37.14). The level viewport (LevelEditor) and the asset editor previews reuse it. Loaded at run time by the RocksStrata host
// (DynamicModules) as a LevelEditor dependency.
public sealed class EditorViewport : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorViewport";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the camera and navigation values (Core math), navigation keys and mouse buttons (Input), the filled view and view modes (RenderData)
    // and its output handle (RenderBase), the viewport element and the command chords (UiCore, UiFramework), and the command text (Localization).
    protected override string[] PublicDependencies => ["Core", "Input", "RenderData", "RenderBase", "UiCore", "UiFramework", "Localization"];

    // EditorFramework: the shell scene rendering service (render targets), the shared renderer view settings (section 37.11 item 6) and the shell
    // command registry. EditorShellApi and ModuleLoader: the module start context that finds the shell (section 37.12 item 3).
    protected override string[] PrivateDependencies => ["EditorFramework", "EditorShellApi", "ModuleLoader"];
}
