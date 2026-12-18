using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Terrain editor (Docs/Design/Terrain section 5.7, TN2d4): the editor side of terrain editing. Stage TN2d4a2 adds the undo record step of
// a terrain edit (TerrainRectChangeStep — a Strata structural step that swaps rectangle values and edit layer entries back and forth) and
// the editor change sink (TerrainEditorChangeSink) that gathers the TerrainTools change records of one operation into the open Transaction.
// Stages TN2d4c1-c3 add the merge processor (TerrainEditorMerge), the editor paint layer source (TerrainEditorPaintLayers) and the edit
// world service (TerrainEditorWorldService) that the module registers with the shell. Loaded at run time by the RocksStrata host
// (StrataFeatureModules, DynamicModules). A later stage adds the save side. Stage TN3c1 adds the editor collision source
// (TerrainEditorCollisionSource) that answers the merge with layer info collision values and physical material values.
public sealed class TerrainEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "TerrainEditor";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4): the startup
    // registers with the shell world services and fails without the shell, so hosts without a shell (EditorTests engine group starts)
    // never start it.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    // EditorBackend: the Transaction history, the structural step interface and the recorded subobject entry points. TerrainTools: the change
    // sink interface, the change records and the swap functions. Terrain: the component edit source and the merge requests. World: the
    // edit World whose components the records name.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "EditorBackend", "TerrainTools", "Terrain", "World"];

    // Config: the merge processor reads the project setting TerrainSettings::updateEditLayersDuringInteractiveChanges from the World
    // settings context. AssetDatabase: the paint layer and collision sources read the layer info assets from the editor package set.
    // PhysicsAssets: the collision source reads physical material assets (ReadPhysicalBodyMaterial). ModuleLoader:
    // the module entry. EditorShellApi: finding the shell. EditorFramework: the shell module, so the module shuts down before the
    // shell's world service list that holds its registration token.
    protected override string[] PrivateDependencies => ["Config", "AssetDatabase", "PhysicsAssets", "ModuleLoader", "EditorShellApi", "EditorFramework"];
}
