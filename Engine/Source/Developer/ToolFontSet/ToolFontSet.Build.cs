using Rocks.Build;
using Rocks.Build.Rules;

// Tool font set (Docs/Design/RocksStrata section 16.4): reads the ICU data and the repository's tool fonts (Roboto, DroidSansMono, Nanum Gothic,
// Noto Naskh Arabic, DroidSansFallback for CJK and box drawing, and a color emoji face from Engine/Source/ThirdParty) and composes the composite font spec that UI tools (the UI gallery,
// Rocks Strata) hand to FontText. It only uses TextLayout types; creating the backend (TextLayoutBackend, ClientOnly) stays with the caller, so this
// Developer module never depends on a ClientOnly module. Replaced by the engine default font asset (Docs/Design/Font FT3).
public sealed class ToolFontSet : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ToolFontSet";

    protected override string[] PublicDependencies => ["TextLayout"];

    protected override string[] PrivateDependencies => ["HostConfig"];
}
