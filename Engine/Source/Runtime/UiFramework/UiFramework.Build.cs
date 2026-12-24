using Rocks.Build;
using Rocks.Build.Rules;

// UI elements and input routing on the Game lane. Platform and rendering are connected separately.
public sealed class UiFramework : EngineModuleRules
{
    protected override string ModuleName => "UiFramework";

    // Md4c parses markdown for MarkdownView (Docs/Design/UiToolkit/28-Markdown.ko.md section 28.1).
    // TraceCapture: UiStatisticsPublisher publishes the per-frame UI statistics as trace counters (section 53.10.4).
    protected override string[] PrivateDependencies => ["PlatformBase", "Md4c", "TraceCapture"];

    // MaterialRuntime/MaterialSchema back MaterialBrush (the dynamic material instance value table, Docs/Design/UiToolkit
    // section 41.12).
    protected override string[] PublicDependencies => ["UiCore", "TextLayout", "Localization", "MaterialSchema", "MaterialRuntime"];
}
