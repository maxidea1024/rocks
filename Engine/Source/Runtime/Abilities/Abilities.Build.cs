using Rocks.Build;
using Rocks.Build.Rules;

// Ability system module (Docs/Design/Abilities, stage AB1): the counterpart of the UE GameplayAbilities plugin. AbilitySystemComponent keeps the
// attributes of an actor, the effects that change them and the tags they grant. Generated headers are <Abilities/*.generated.h>, module
// registration is rocks::generated::Abilities::RegisterModuleTypes (called by RegisterAbilitiesTypes), and the identity spec is
// Abilities.rocksids.json.
public sealed class Abilities : EngineModuleRules
{
    protected override string ModuleName => "Abilities";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime, Curves, CurveAssets: effects are assets and their numbers can follow a curve table row (section 3.2).
    // Gameplay: the movement modes an ability waits for (section 7.2). The module also uses the player state that owns the ability
    // system of a pawn (section 2.7) and the input component the abilities listen to (section 6.7).
    // GameplayTasks: the component runs ability tasks (UE UAbilitySystemComponent derives from UGameplayTasksComponent).
    // InputActions: AbilityInputMap pairs input actions with ability input tags (section 6.7).
    // ScriptWorld: the base of the World object that Sparks calls and the hit struct it uses (section 9.3).
    protected override string[] PublicDependencies => ["ObjectRuntime", "AssetRuntime", "Curves", "CurveAssets", "Tags", "World", "Gameplay", "GameplayTasks", "InputActions", "ScriptWorld"];

    // Config, Engine: the console commands and the settings of the running engine they are bound to (section 11.1.2).
    // GameplayDebugger: the Abilities category of the gameplay debugger (Docs/Design/GameplayDebugger section 4.3).
    // EngineAssets: the asset manager the effects are read with (section 3.4).
    // ObjectSerialization: turns the saved state into the text that scripts keep (section 10.3).
    // PropertyBinding: writes the parameters of an ability definition into the ability object (section 6.1).
    // TraceCapture: the abilities trace channel (section 11.1.3).
    // WorldIntegration: the mesh components a placement preview copies (section 7.4).
    protected override string[] PrivateDependencies => ["Config", "Engine", "EngineAssets", "GameplayDebugger", "ObjectSerialization", "PropertyBinding", "TraceCapture", "WorldIntegration"];
}
