using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// View models of the Widget version of the UI budget scenes (Docs/Design/UiToolkit section 51.10, UG6c): UiDemo --budget=GameWidget and
// EditorWidget bind widget properties to the Notify fields of these objects. Widget bindings need reflected objects and the UiDemo
// executable module has no reflection, so the models live in this module. Only UiDemo and the tests link it.
public sealed class UiBudgetModels : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiBudgetModels";

    // Measurement objects: not started by phase (Docs/Design/ModuleLoader section 3.11). The budget scene registers the types into its own
    // registry.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "Localization"];
}
