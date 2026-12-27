using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Procedural mesh editing (Docs/Design/DynamicMesh section 4.7, stage DM7), the counterpart of the UE ProceduralMeshComponentEditor module: saves
// the shape of a ProceduralMeshComponent as a static mesh asset. Loaded at run time by the RocksStrata host (StrataFeatureModules,
// DynamicModules).
public sealed class EditorProceduralMesh : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorProceduralMesh";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // ModuleLoader: the module entry. ProceduralMesh: the component. MeshSource, Mesh, PhysicsAssets, Material: the static mesh values.
    // EditorBackend, AssetDatabase, AssetRuntime, ObjectRuntime: creating the asset and writing its package.
    // Inspector: the details layout with the button. EditorFramework: the path dialog. ToolElements, UiFramework, UiCore: the button and the
    // error dialog. Localization: their texts.
    protected override string[] PrivateDependencies =>
    [
        "ModuleLoader", "ProceduralMesh", "MeshSource", "Mesh", "PhysicsAssets", "Material", "EditorBackend", "AssetDatabase", "AssetRuntime",
        "ObjectRuntime", "Inspector", "EditorFramework", "ToolElements", "UiFramework", "UiCore", "Localization"
    ];
}
