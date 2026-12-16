using Rocks.Build;
using Rocks.Build.Rules;

// Terrain editor (Docs/Design/Terrain section 5.7, TN2d4): the editor side of terrain editing. Stage TN2d4a2 adds the undo record step of
// a terrain edit (TerrainRectChangeStep — a Strata structural step that swaps rectangle values and edit layer entries back and forth) and
// the editor change sink (TerrainEditorChangeSink) that gathers the TerrainTools change records of one operation into the open Transaction.
// Later stages add the merge processor and the save side.
public sealed class TerrainEditor : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "TerrainEditor";

    // EditorBackend: the Transaction history, the structural step interface and the recorded subobject entry points. TerrainTools: the change
    // sink interface, the change records and the swap functions. Terrain: the component edit source and the merge requests. World: the
    // edit World whose components the records name.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "EditorBackend", "TerrainTools", "Terrain", "World"];

    // Config: the merge processor reads the project setting TerrainSettings::updateEditLayersDuringInteractiveChanges from the World
    // settings context.
    protected override string[] PrivateDependencies => ["Config"];
}
