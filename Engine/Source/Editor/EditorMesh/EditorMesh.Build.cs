using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Mesh editors (Docs/Design/MeshEditor section 6, MX1): registers the StaticMesh and SkeletalMesh asset kinds and the static and skeletal
// mesh asset editors (windows with a dock area of a Viewport placeholder and a Details tab on the shell asset editor host). Loaded at run
// time by the RocksStrata host (StrataFeatureModules, DynamicModules) after EditorMaterial.
public sealed class EditorMesh : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorMesh";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell extensions and fails without the shell.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. EditorShellApi: finding the shell. EditorFramework: the shell extensions (asset kind, asset editor)
    // and the command sets. ObjectRuntime, Mesh: the mesh types. ToolElements, UiFramework, UiCore: the dock area and the tab labels.
    // TextLayout: the wrapped viewport hint. Localization: the tab and kind names.
    // The later stages add their own dependencies (section 6.2 item 2).
    protected override string[] PrivateDependencies =>
    [
        "ObjectRuntime", "ModuleLoader", "EditorShellApi", "EditorFramework", "Mesh", "ToolElements", "UiFramework", "UiCore",
        "TextLayout", "Localization"
    ];
}
