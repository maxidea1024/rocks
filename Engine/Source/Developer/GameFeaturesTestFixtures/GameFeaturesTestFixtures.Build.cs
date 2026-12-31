using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// GameFeatures reflection test fixture module (Docs/Design/ModularGameplay section 6.9, MG6). Owns game feature actions whose data the tests can make
// wrong, and the identity spec (GameFeaturesTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class GameFeaturesTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "GameFeaturesTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["GameFeatures"];
}
