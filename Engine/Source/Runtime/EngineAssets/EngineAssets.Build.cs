using Rocks.Build;
using Rocks.Build.Rules;

// Engine connection of the asset runtime (Docs/Design/AssetSystem section 11.8, stage A1e): EngineAssetsSubsystem owns the game's
// AssetManager, pumps it before the World tick, steps the asset object registry GC at the end of the frame, injects the engine frame
// predicate for LoadBlocking and shuts the manager down in the engine shutdown order. Settings are asset.* console variables registered
// by RegisterEngineAssetsSettings. ComponentAssetLoader is the World subsystem that turns component asset references into leases and
// delivers load copies (Docs/Design/EngineRuntime chapter 33).
public sealed class EngineAssets : EngineModuleRules
{
    protected override string ModuleName => "EngineAssets";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // TextCatalog: HostCookedTexts.h gives hosts the cooked text files of a cooked manifest as TextCatalog CookedTextFile rows
    // (Docs/Design/Localization section 7.6 LZ5b2c3).
    protected override string[] PublicDependencies => ["Engine", "AssetRuntime", "TextCatalog"];

    // Localization: the asset culture follows the default text context provider (Docs/Design/Localization section 6.5 LZ5d4 —
    // DefaultTextContextProvider, CultureTag). Not used by the public headers.
    protected override string[] PrivateDependencies => ["Localization"];
}
