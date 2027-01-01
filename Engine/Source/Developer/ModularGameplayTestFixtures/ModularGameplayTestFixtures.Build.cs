using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// ModularGameplay reflection test fixture module (Docs/Design/ModularGameplay section 4.8, MG3). Owns an actor and a component that take part in the
// init states of an actor, and the identity spec (ModularGameplayTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class ModularGameplayTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ModularGameplayTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["ModularGameplay", "Tags", "World"];
}
