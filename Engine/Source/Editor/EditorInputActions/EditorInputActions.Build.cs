using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Input action editors (Docs/Design/InputActions/09-Editor.ko.md, stage IA6c), the counterpart of the UE InputEditor module: the asset kinds
// and the details layouts of input actions, input contexts and haptic effects. Stage IA6c1 holds the calculations the layouts edit with:
// grouping and reordering mappings, keeping the action list of a context in step with its mappings, and compacting curve asset slots.
public sealed class EditorInputActions : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorInputActions";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // InputActions: the edited data. CurveAssets: the curve asset slot constant. ObjectRuntime: the object handles of the context actions.
    protected override string[] PrivateDependencies => ["InputActions", "CurveAssets", "ObjectRuntime"];
}
