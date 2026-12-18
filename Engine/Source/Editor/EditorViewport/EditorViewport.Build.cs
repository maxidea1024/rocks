using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Rocks Strata reusable viewport (Docs/Design/RocksStrata section 37 STD189, UE SEditorViewport and FEditorViewportClient): the viewport UI element
// that draws a shell scene render target, the editor camera value, the UE camera navigation (perspective drags, orbit, flight, orthographic pan and
// zoom, wheel), the view fill and the Frame Selected framing. The level viewport (LevelEditor) and the asset editor previews reuse it.
public sealed class EditorViewport : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorViewport";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the camera and navigation values (Core math), navigation keys and mouse buttons (Input), the filled view (RenderData) and its output
    // handle (RenderBase), and the viewport element (UiCore, UiFramework).
    protected override string[] PublicDependencies => ["Core", "Input", "RenderData", "RenderBase", "UiCore", "UiFramework"];

    // EditorFramework: the shell scene rendering service (render targets) and the shared renderer view settings
    // (section 37.11 item 6).
    protected override string[] PrivateDependencies => ["EditorFramework"];
}
