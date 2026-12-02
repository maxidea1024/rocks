using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Window host (Docs/Design/UiToolkit section 33): connects ui::Application to PlatformWindow windows. Window services (text input, cursor, screen
// color, links), the font text shaper over a caller-made text backend, and later the multi-window frame loop and standalone UI rendering. Runtime
// module: it never depends on TextLayoutBackend (ClientOnly) - the caller creates the backend - so Developer modules (ToolElements) may use it.
public sealed class UiWindowHost : EngineModuleRules
{
    protected override string ModuleName => "UiWindowHost";

    // Starts with PlatformWindow (Default): a module must not start before a module it depends on (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    protected override string[] PublicDependencies => ["UiFramework", "UiRender", "PlatformWindow", "TextLayout"];

    protected override string[] PrivateDependencies => ["Localization"];
}
