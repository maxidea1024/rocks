using Rocks.Build;
using Rocks.Build.Rules;

// Plant graph editor (Docs/Design/Foliage chapter 21): registers the plant graph asset kind and its editor window (preview, graph, details,
// palette, find results and messages tabs), and computes the viewed node on its own thread. PlantGraph.rocksplugin loads it in the phase
// PostEngineInit, after the shell module: the startup registers with the shell and fails without it.
public sealed class PlantGraphEditor : PluginModuleRules
{
    protected override string ModuleName => "PlantGraphEditor";

    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader and EditorShellApi: the module entry and finding the shell. EditorFramework and EditorBackend: the shell extensions, asset
    // kinds, notices, messages, the asset session and the recorded edits. AssetDatabase and AssetRuntime: the open packages. PlantGraph,
    // PlantGraphTools, PlantGraphExport, NodeGraph and NodeGraphTools: the asset, its nodes and computation, the meshes and images the nodes
    // read, and the clipboard text. GraphView: the canvas, the palette, the node details and the search. Inspector, PropertyBinding and
    // ContentHashing: the rows of the exposed values, their targets and noticing their changes. EditorViewport and RenderData: the
    // preview viewport and the seed points. EngineAssets, World, WorldIntegration, Mesh, ProceduralMesh, Material and
    // ObjectRuntime: the trunk and leaf components of the preview. Config: the preview lighting settings. Input: the default keys.
    // PlatformWindow: the clipboard of the messages. ToolElements, UiFramework and UiCore: the window content. Task and PlatformBase: the
    // workers and the thread of the computation. Localization: the text.
    protected override string[] PrivateDependencies => ["AssetDatabase", "AssetRuntime", "Config", "ContentHashing", "EditorBackend", "EditorFramework",
        "EditorShellApi", "EditorViewport", "EngineAssets", "GraphView", "Input", "Inspector", "Localization", "Material", "Mesh", "ModuleLoader", "NodeGraph",
        "NodeGraphTools", "ObjectRuntime", "PlantGraph", "PlantGraphExport", "PlantGraphTools", "PlatformBase", "PlatformWindow", "ProceduralMesh", "PropertyBinding", "RenderData",
        "Task", "ToolElements", "UiCore", "UiFramework", "World", "WorldIntegration"];
}
