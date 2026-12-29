using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Inspector cells of the curve sources (Docs/Design/RocksStrata section 29.8, stage ST6d23), the curve part of the UE DetailCustomizations
// module: draws and edits the curve of a FloatCurveSource, VectorCurveSource or ColorCurveSource inside its row. Loaded at run time by the
// RocksStrata host (StrataFeatureModules, DynamicModules).
public sealed class EditorCurves : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorCurves";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. Curves, CurveAssets: the edited values. AssetDatabase, AssetRuntime, ObjectRuntime: reading the external
    // curve asset. EditorBackend: the asset session and the command results. EditorFramework: the path dialog of the "Create External Curve" button.
    // Inspector: the value cells. ToolElements: the curve view and the error dialog.
    // UiFramework, UiCore, Localization: the cell and its texts.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "Curves", "CurveAssets", "AssetDatabase", "AssetRuntime", "ObjectRuntime", "EditorBackend", "EditorFramework", "Inspector",
        "ToolElements", "UiFramework", "UiCore", "Localization"
    ];
}
