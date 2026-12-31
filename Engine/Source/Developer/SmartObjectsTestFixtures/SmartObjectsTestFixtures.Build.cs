using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// SmartObjects reflection test fixture module (Docs/Design/SmartObject section 3.7, SMO2). Owns the test slot behaviors, a free value of
// definitions and slots, a condition schema with an extra context value and its user, and the identity spec (SmartObjectsTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class SmartObjectsTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "SmartObjectsTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["SmartObjects", "WorldConditions", "WorldConditionsTestFixtures"];
}
