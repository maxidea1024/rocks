using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// PlatformWindow test fixture module (Docs/Design/UiToolkit section 36.9). Owns the OS side of the window tests that must speak the native
// API directly — on Windows the OLE file drop probe that calls the IDropTarget registered on a hidden window with a fake IDataObject, and
// the UI Automation client that reads and presses a window like a screen reader (section 53.14).
// Native code lives in Private/<Platform>/ (platform boundary policy); other platforms return Unsupported. Only the EngineTests executable
// and UiDemo --accessibility-check depend on it.
public sealed class PlatformWindowTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlatformWindowTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11).
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["PlatformWindow"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        bool windows = context.Platform == NativePlatform.Windows;
        NativeModuleInput input = base.Configure(context);
        return input with
        {
            // ole32 and uuid: the probe calls the registered drop target through COM interfaces (IDropTarget, IDataObject) and
            // the accessibility client creates IUIAutomation; oleaut32 reads its BSTR and SAFEARRAY answers.
            Sources = [ModuleEntrySource(context), .. context.Sources($"{backend}/{(windows ? "Win64" : "Unsupported")}")],
            SystemLibraries = windows ? ["user32", "ole32", "uuid", "oleaut32"] : []
        };
    }
}
