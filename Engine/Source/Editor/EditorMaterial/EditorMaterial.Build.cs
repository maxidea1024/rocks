using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Material editor (Docs/Design/MaterialEditor section 5.8, ME1c): registers the Material asset kind, the material asset editor (a window
// with a dock area of Viewport, Details and Graph tabs on the shell asset editor host) and the material pre-save hook (references are
// matched before a save). The node registry reuses the MaterialCook catalog. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules) after Inspector and GraphView.
public sealed class EditorMaterial : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorMaterial";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. EditorShellApi: finding the shell. EditorFramework: the shell extensions (asset kind, asset editor,
    // pre-save hook) and the command sets. EditorBackend: graph editing sessions and the pre-save hook arguments. GraphView: the graph
    // canvas and its session model. AssetDatabase: the editor package set. AssetCooker: the dependency opener of the reference sync.
    // MaterialCook: the node catalog and the reference sync. Material, MaterialSchema, NodeGraph: the material type and its graph.
    // NodeGraphTools: the fragment JSON context of the canvas clipboard.
    // ToolElements, UiFramework, UiCore: the dock area and the tab labels. TextLayout: the wrapped viewport hint. Localization: the
    // tab and kind names.
    protected override string[] PrivateDependencies =>
    [
        "ObjectRuntime", "ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "GraphView", "AssetDatabase",
        "AssetCooker", "MaterialCook", "Material", "MaterialSchema", "NodeGraph", "NodeGraphTools", "ToolElements", "UiFramework", "UiCore", "TextLayout",
        "Localization"
    ];
}
