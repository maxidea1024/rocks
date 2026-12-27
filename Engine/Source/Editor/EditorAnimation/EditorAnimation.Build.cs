using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Animation asset editors (Docs/Design/AnimationGraph section 21.2, Docs/Design/AnimationBlend section 10, Docs/Design/AnimationComposition
// section 13): the graph, composition and blend editors share the character preview. Registers the animation blend kind and its editor for
// now. Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class EditorAnimation : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorAnimation";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. PlatformWindow: the clipboard.
    // Animation: the axes and samples of a blend. AnimationRuntime: the sample layout and weights that playback uses. AnimationTools: the
    // sample moves of the blend draft. ToolElements, UiFramework, UiCore: the grid view, its tool bar and number fields. Localization: the texts. EditorBackend, AssetDatabase, ObjectRuntime: reading the open blend
    // asset and writing it as one undo record (Docs/Design/AnimationBlend section 10.6.1). AssetRuntime: the key frames of the clips that
    // the blend analysis measures. EditorFramework: the shell extensions and asset kinds, the assets dragged from the Asset Browser and the
    // shared edit commands (section 10.5.5). Inspector: the layout of the Asset Details and its asset fields (section 10.6.2).
    protected override string[] PrivateDependencies =>
    [
        "Animation", "AnimationRuntime", "AnimationTools", "ToolElements", "UiFramework", "UiCore", "Localization",
        "EditorBackend", "AssetDatabase", "ObjectRuntime", "AssetRuntime", "EditorFramework", "Inspector",
        "ModuleLoader", "EditorShellApi", "PlatformWindow"
    ];
}
