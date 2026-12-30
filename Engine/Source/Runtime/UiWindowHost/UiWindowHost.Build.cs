using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Window host (Docs/Design/UiToolkit section 33): connects ui::Application to PlatformWindow windows. Window services (text input, cursor, screen
// color, links), the font text shaper over a caller-made text backend, the window and multi-window frame loop (UiWindow, UiWindowSet) and
// standalone UI rendering for programs without the engine renderer. Runtime module: it never depends on TextLayoutBackend (ClientOnly) - the
// caller creates the backend - so Developer modules (ToolElements) may use it.
public sealed class UiWindowHost : EngineModuleRules
{
    protected override string ModuleName => "UiWindowHost";

    // Starts with PlatformWindow (Default): a module must not start before a module it depends on (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    protected override string[] PublicDependencies => ["UiFramework", "UiRender", "PlatformWindow", "TextLayout", "RenderBase", "ModuleLoader"];

    protected override string[] PrivateDependencies => ["Localization", "HostConfig", "AssetRuntime", "Config", "Task"];
}
