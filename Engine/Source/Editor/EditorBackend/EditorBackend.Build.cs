using Rocks.Build;
using Rocks.Build.Rules;

// Editor backend (Docs/Design/RocksStrata sections 4 and 15): the headless editing core of Rocks Strata - transactions (undo/redo over the object
// edit entry points), and later selection, typed commands and edit documents. It has no UI and no device, so EditorTests runs it without a window.
// Editor module: built only into Editor targets and CompileWithEditor programs.
public sealed class EditorBackend : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorBackend";

    protected override string[] PublicDependencies => ["ObjectRuntime"];
}
