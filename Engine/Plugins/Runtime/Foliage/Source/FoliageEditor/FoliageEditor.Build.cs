using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Foliage editor (Docs/Design/Foliage chapter 11): the editor side of the Foliage plugin. The undo steps of foliage edits, the change sink
// that records strokes into the editor transaction, and the selection of plants per edited World.
public sealed class FoliageEditor : PluginModuleRules
{
    protected override string ModuleName => "FoliageEditor";

    protected override UnityMode Unity => UnityMode.On;

    // Loaded after the shell module, like the other editor feature modules: the startup registers with the shell world services and fails
    // without the shell, so hosts without a shell never start it.
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // Foliage, FoliageTools: the cells, the strokes and the edits. EditorBackend: the transaction history, the structural steps, the recorded
    // spawn and destroy entry points, and the world services. EditorShellApi: finding the shell. ModuleLoader: the module entry. ObjectRuntime,
    // World: the edited World.
    protected override string[] PrivateDependencies => ["EditorBackend", "EditorShellApi", "Foliage", "FoliageTools", "ModuleLoader", "ObjectRuntime", "World"];
}
