using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Node graph screen (Docs/Design/NodeGraph section 11, UE GraphEditor): the graph canvas, node and pin visuals, wires, selection, drag and the
// minimal node menu that domain editors (material, sound graph, AI) show their graph documents with. Edits go through a GraphViewModel: the
// editor document session (EditorBackend GraphEditing) or a standalone mutator (gallery, tests). Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules).
public sealed class GraphView : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "GraphView";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // Public: the model reads and edits graph documents (NodeGraph) through the editor session and commands (EditorBackend); the canvas is a UI
    // element (UiCore, UiFramework); command titles are Text (Localization); the node creation menu collects, searches and builds actions
    // with NodeGraphTools (section 11.4.7 NG5e1).
    protected override string[] PublicDependencies =>
        ["Core", "NodeGraph", "NodeGraphTools", "EditorBackend", "UiCore", "UiFramework", "Localization"];

    // ModuleLoader: the module entry. EditorFramework and EditorShellApi: the parts gallery page extension and its self-check context (section
    // 11.4 NG5b3). PlatformWindow: the clipboard of the node creation menu search box and the pin value text boxes (section 11.4.7 NG5e1,
    // NG5e2). SpatialIndex: the node and wire grids that find what is on screen and under the pointer (section 11.4.16 NG6f). ToolElements:
    // the color pin value picker button (section 11.4.7 NG5e2 GD-V54).
    protected override string[] PrivateDependencies => ["ModuleLoader", "EditorFramework", "EditorShellApi", "PlatformWindow", "SpatialIndex",
        "ToolElements"];
}
