using Rocks.Build;
using Rocks.Build.Rules;

// Tool-only UI elements (Docs/Design/RocksStrata section 5): docking and layout persistence, the menu bar, the color picker family, charts and
// flame charts, action buttons, notice boxes, inline rename, breadcrumbs and the timeline scrubber. Shipping games do not use them, so they live
// in a Developer module: Rocks Strata, tool programs (Rocks Lens, the UI gallery) and non-Release game builds link it, Release games do not.
public sealed class ToolElements : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ToolElements";

    protected override string[] PublicDependencies => ["UiFramework"];
}
