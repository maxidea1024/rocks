using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// The font service of a game (Docs/Design/Font section 15.6): reads the ICU data and the engine font from cooked engine assets and makes the text
// shaper the game UI draws with. ClientOnly like TextLayoutBackend, whose library it starts: server targets draw no text. The host that owns the
// UI renderer owns the service. Shipping targets link it, so the cooker links it too (policy check cooker-module-set).
public sealed class GameFonts : EngineModuleRules
{
    protected override string ModuleName => "GameFonts";

    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Starts with UiWindowHost (Default): a module must not start before a module it depends on (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    // AssetRuntime: asset ids and the asset manager the fonts load from. UiFramework: the text shaper.
    protected override string[] PublicDependencies => ["AssetRuntime", "UiFramework"];

    // Font: the engine font and ICU data assets. UiWindowHost: FontText and its settings. UiWorld: UiAssetFonts.
    protected override string[] PrivateDependencies => ["Font", "Localization", "TextLayout", "TextLayoutBackend", "UiWindowHost", "UiWorld"];
}
