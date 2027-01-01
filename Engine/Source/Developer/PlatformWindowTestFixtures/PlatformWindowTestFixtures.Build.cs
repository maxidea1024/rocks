using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// PlatformWindow test fixture module (Docs/Design/UiToolkit section 36.9). Owns the OS side of the window tests that must speak the native
// API directly — on Windows the OLE file drop probe that calls the IDropTarget registered on a hidden window with a fake IDataObject, and
// the UI Automation client that reads and presses a window like a screen reader (section 53.14), and on macOS the text that an input method
// sends to a window (section 19.2).
// Native code lives in Private/<Platform>/ (platform boundary policy); other platforms return Unsupported. Only the EngineTests executable,
// UiDemo --accessibility-check and SandboxSource --self-test depend on it.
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
        string inputMethodStub = $"{backend}/Unsupported/UnsupportedInputMethodText.cpp";
        bool windows = context.Platform == NativePlatform.Windows;
        bool mac = context.Platform == NativePlatform.MacOS;
        NativeModuleInput input = base.Configure(context);
        return input with
        {
            // ole32 and uuid: the probe calls the registered drop target through COM interfaces (IDropTarget, IDataObject) and
            // the accessibility client creates IUIAutomation; oleaut32 reads its BSTR and SAFEARRAY answers.
            // Windows has everything but the input method text; macOS has only that.
            Sources = windows
                ? [ModuleEntrySource(context), .. context.Sources($"{backend}/Win64"), context.PathInRoot(inputMethodStub)]
                : mac
                    ? [ModuleEntrySource(context), .. context.Sources($"{backend}/Mac", $"{backend}/Unsupported")
                        .Where(source => Path.GetFileName(source) != Path.GetFileName(inputMethodStub))]
                    : [ModuleEntrySource(context), .. context.Sources($"{backend}/Unsupported")],
            SystemLibraries = windows ? ["user32", "ole32", "uuid", "oleaut32"] : [],
            Frameworks = mac ? ["Cocoa"] : []
        };
    }
}
