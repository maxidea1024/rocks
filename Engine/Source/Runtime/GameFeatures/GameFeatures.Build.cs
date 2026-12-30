using Rocks.Build;
using Rocks.Build.Rules;

// Game feature module (Docs/Design/ModularGameplay chapters 5 and 6, stage MG6): the counterpart of the UE GameFeatures plugin. A game feature is a
// plugin whose descriptor has a gameFeature entry. Its data asset GameFeatureData lists the GameFeatureAction objects that run while the
// feature is on and the assets to load first. The generated headers are <GameFeatures/*.generated.h>, the module registration is
// RegisterGameFeaturesTypes and the identity spec is GameFeatures.rocksids.json.
public sealed class GameFeatures : EngineModuleRules
{
    protected override string ModuleName => "GameFeatures";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the asset base of the data asset. Engine: GameFeatureSubsystem is an engine subsystem. Gameplay: GameFeatureInstance is a game
    // instance subsystem. InputActions, ModularGameplay and World: the entries of the actions that add input contexts and components. ScriptWorld:
    // the base of the World object that Sparks calls (section 6.9).
    protected override string[] PublicDependencies => ["ObjectRuntime", "AssetRuntime", "Engine", "Gameplay", "InputActions", "ModularGameplay", "ScriptWorld", "World"];

    // Projects: the enabled plugins the host lists. EngineAssets: the asset manager. ModuleLoader: the host services.
    protected override string[] PrivateDependencies => ["Config", "EngineAssets", "ModuleLoader", "Projects"];
}
