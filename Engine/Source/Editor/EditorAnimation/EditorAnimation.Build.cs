using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Animation asset editors (Docs/Design/AnimationGraph section 21.2, Docs/Design/AnimationBlend section 10, Docs/Design/AnimationComposition
// section 13): the graph, composition and blend editors share the character preview. Holds the blend grid view (AB8d) for now; the asset
// kinds and editors register with the shell in the later stages, which add this module to RocksStrata.
public sealed class EditorAnimation : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorAnimation";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // Animation: the axes and samples of a blend. AnimationRuntime: the sample layout and weights that playback uses. AnimationTools: the
    // sample moves of the blend draft. ToolElements, UiFramework, UiCore: the grid view, its tool bar and number fields. PlatformWindow:
    // the clipboard of the number fields. Localization: the texts. EditorBackend, AssetDatabase, ObjectRuntime: reading the open blend
    // asset and writing it as one undo record (Docs/Design/AnimationBlend section 10.6.1). AssetRuntime: the key frames of the clips that
    // the blend analysis measures. EditorFramework: the assets dragged from the Asset Browser and the shared edit commands (section 10.5.5).
    protected override string[] PrivateDependencies =>
    [
        "Animation", "AnimationRuntime", "AnimationTools", "ToolElements", "UiFramework", "UiCore", "PlatformWindow", "Localization",
        "EditorBackend", "AssetDatabase", "ObjectRuntime", "AssetRuntime", "EditorFramework"
    ];
}
