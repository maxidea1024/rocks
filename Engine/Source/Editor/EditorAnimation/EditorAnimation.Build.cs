using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Animation asset editors (Docs/Design/AnimationGraph section 21.2, Docs/Design/AnimationBlend section 10, Docs/Design/AnimationComposition
// section 13): the graph, composition and blend editors share the character preview. Registers the animation blend, animation
// graph and animation composition kinds and their editors. Loaded at run time by the RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class EditorAnimation : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorAnimation";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // ObjectRuntime, MetaSchema: the user settings of the timeline (their generated Settings reflection).
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "MetaSchema"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. PlatformWindow: the clipboard.
    // Animation: the axes and samples of a blend. AnimationRuntime: the sample layout and weights that playback uses. AnimationTools: the
    // sample moves of the blend draft. ToolElements, UiFramework, UiCore: the grid view, its tool bar and number fields. Localization: the texts. EditorBackend, AssetDatabase: reading the open blend
    // asset and writing it as one undo record (Docs/Design/AnimationBlend section 10.6.1). AssetRuntime: the key frames of the clips that
    // the blend analysis measures. AnimationGraph, AnimationGraphTools, NodeGraph: the graph asset, its node types and the compile before a
    // save. NodeGraphTools, GraphView: the graph canvas with its clipboard text, the graph trail and the find results (Docs/Design/AnimationGraph
    // section 24). AssetCooker: opening the assets a graph uses. ContentHashing: the id of the preview asset and the
    // comparison of its content (section 24.5). EditorFramework: the shell extensions and asset kinds, the assets dragged from the Asset Browser and the
    // shared edit commands (section 10.5.5). Inspector: the layout of the Asset Details and its asset fields (section 10.6.2).
    // ObjectSerialization: comparing the settings of the events before a composition is written (Docs/Design/AnimationComposition
    // section 13.14.3). EditorViewport, World, WorldIntegration: the character preview (Docs/Design/AnimationGraph section 23.5). Engine: the characters of the games that run in the editor (section 26.6). Mesh: the skeletal meshes of
    // a skeleton (section 23.4). Config: the user settings.
    // SkeletonView: the bones, sockets and names over the character and the Bones menu (section 23.8.1), and the buttons of the related assets in the
    // tool bar (Docs/Design/AnimationBlend section 10.11.7).
    // ReflectionText: the clipboard text of the events, with their settings (Docs/Design/AnimationComposition section 13.16.7).
    // IkRig, IkRigTools: the rig asset, its solvers and the edits of its goals and chains (Docs/Design/IkRig section 6). IkRigAnimation: the
    // bones of a mesh in the form that the rig reads.
    // LevelAssets, LevelAssetsEditor, Prefab, PrefabEditor: the types and index tags of the levels and prefabs that may use a slot of a skeleton (section 13.17.5).
    protected override string[] PrivateDependencies =>
    [
        "Animation", "AnimationRuntime", "AnimationTools", "AnimationGraph", "AnimationGraphTools", "NodeGraph", "NodeGraphTools", "GraphView", "AssetCooker",
        "ToolElements", "UiFramework", "UiCore", "Localization",
        "EditorBackend", "AssetDatabase", "ObjectSerialization", "ReflectionText", "AssetRuntime", "EditorFramework", "Inspector",
        "ModuleLoader", "EditorShellApi", "PlatformWindow", "ContentHashing", "Config",
        "EditorViewport", "Engine", "IkRig", "IkRigAnimation", "IkRigTools", "LevelAssets", "LevelAssetsEditor", "Mesh", "Prefab", "PrefabEditor", "SkeletonView", "World", "WorldIntegration"
    ];
}
