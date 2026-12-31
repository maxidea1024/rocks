using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// UiWidget reflection test fixture module (Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md section 53.5.3 item 6, UH1c2).
// Owns the view model test classes whose object reference and value fields carry change notification (long source paths), a
// controller user widget with a notifying reference (definition paths) and the identity spec (UiWidgetTestFixtures.rocksids.json).
// Only the EngineTests executable depends on it.
public sealed class UiWidgetTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiWidgetTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["ObjectRuntime", "UiWidget"];
}
