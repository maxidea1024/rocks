using Rocks.Build;
using Rocks.Build.Rules;

// Modular gameplay module (Docs/Design/ModularGameplay chapters 3 and 4, stages MG2 to MG4): the counterpart of the UE ModularGameplay plugin.
// ActorExtensionSubsystem adds requested components to the actors that receive them and tells handlers when those actors come and go. The framework
// component bases live in Gameplay; this module does not know game features. It also keeps the init states the features of one actor go through, and
// ActorExtensionSystem gives Sparks both. The generated headers are <ModularGameplay/*.generated.h>, the module registration is
// RegisterModularGameplayTypes and the identity spec is ModularGameplay.rocksids.json.
public sealed class ModularGameplay : EngineModuleRules
{
    protected override string ModuleName => "ModularGameplay";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld: the base of the World object that Sparks calls (section 4.7).
    protected override string[] PublicDependencies => ["ObjectRuntime", "Tags", "World", "Gameplay", "ScriptWorld"];

    protected override string[] PrivateDependencies => ["Config", "Engine"];
}
