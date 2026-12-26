using Rocks.Build;
using Rocks.Build.Rules;

// Game feature actions of the ability system (Docs/Design/Abilities section 11.2.2, stage AB10e): while a game feature is on, its actors receive ability
// kits and attribute sets start from other values. The counterparts are the Lyra UGameFeatureAction_AddAbilities and the UE
// UGameFeatureAction_AddAttributeDefaults. The module is separate so that neither Abilities nor GameFeatures links the other. Generated headers are
// <AbilityFeatures/*.generated.h>, module registration is RegisterAbilityFeaturesTypes and the identity spec is AbilityFeatures.rocksids.json.
public sealed class AbilityFeatures : EngineModuleRules
{
    protected override string ModuleName => "AbilityFeatures";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Abilities: the kits and attribute set entries the actions hold. GameFeatures: the base of the actions. World: the actor class of an entry.
    protected override string[] PublicDependencies => ["Abilities", "GameFeatures", "ObjectRuntime", "World"];

    // ModularGameplay: the actors that accept extensions.
    protected override string[] PrivateDependencies => ["ModularGameplay"];
}
