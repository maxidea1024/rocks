using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Input action editors (Docs/Design/InputActions/09-Editor.ko.md, stage IA6c), the counterpart of the UE InputEditor module: the asset kinds
// and the details layouts of input actions, input contexts and haptic effects. Stage IA6c1 holds the calculations the layouts edit with:
// grouping and reordering mappings, keeping the action list of a context in step with its mappings, and compacting curve asset slots. Stage
// IA6c3 adds the key box: the key list with its search, and listening for the next key.
public sealed class EditorInputActions : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorInputActions";

    // Loaded after the shell module, like the other editor feature modules (Docs/Design/RocksStrata section 6.3 step 4).
    protected override LoadingPhase LoadingPhase => LoadingPhase.PostEngineInit;

    protected override string[] PublicDependencies => ["Core"];

    // InputActions: the edited data. CurveAssets: the curve asset slot constant. ObjectRuntime: the object handles of the context actions.
    // Input and UiCore: the key and button display names. Localization: the text. ToolElements: the text comparison and the highlight of the
    // key search. UiFramework and TextLayout: the controls of the key box. PlatformWindow: the gamepads it listens to and the clipboard of the
    // search box. PlatformBase: the failure of an invalid category. ModuleLoader, EditorShellApi: the module entry finding the shell.
    // EditorFramework, EditorBackend: the asset kinds, windows, menus and notifications of the shell and its asset session. AssetDatabase,
    // AssetRuntime: opening the selected actions and filling the new input context (stage IA6c2). Inspector: the layout of the
    // mappings and its asset boxes (stage IA6c4), and the value cells of the chord action, the curves and the mapping name (stage IA6c5).
    // Config: the console variable of the mapping name check. ReflectionText: the clipboard text of copied mappings.
    protected override string[] PrivateDependencies => ["ModuleLoader", "EditorShellApi", "EditorFramework", "EditorBackend", "Inspector", "Config", "AssetDatabase", "AssetRuntime", "InputActions", "CurveAssets", "ObjectRuntime", "Input", "UiCore", "UiFramework", "TextLayout", "Localization", "ReflectionText", "ToolElements", "PlatformWindow", "PlatformBase"];
}
