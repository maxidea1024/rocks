using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Texture graph editor (Docs/Design/TextureGraph.ko.md section 7): registers the texture graph asset kind and its editor window (graph,
// preview and node palette tabs), and exports the outputs of a graph as textures. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules) after EditorTexture.
public sealed class EditorTextureGraph : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorTextureGraph";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework and EditorBackend: the shell extensions, asset
    // kinds, notifications, the asset session and the recorded edits. AssetDatabase and AssetRuntime: the open packages and their bulk data.
    // EditorMaterial: bakes the materials that a graph reads.
    // TextureGraphGpu and RenderBase: previews and exports computed on the render lane.
    // TextureGraph, TextureGraphTools, NodeGraph and NodeGraphTools: the asset, its nodes and evaluation, and the clipboard text. GraphView: the
    // graph canvas and the palette. Inspector and PlatformWindow: the asset field of texture pins and its clipboard. Texture and TextureTools:
    // the textures that a graph reads and writes. ToolElements, UiFramework and UiCore: the window content. Task and PlatformBase: the workers
    // and the time limit of previews. Localization: the text.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "EditorMaterial", "AssetDatabase", "AssetRuntime", "TextureGraph",
        "TextureGraphTools", "TextureGraphGpu", "RenderBase", "NodeGraph", "NodeGraphTools", "GraphView", "Inspector", "PlatformWindow", "Texture", "TextureTools",
        "ToolElements", "UiFramework", "UiCore", "Task", "PlatformBase", "Localization"
    ];
}
