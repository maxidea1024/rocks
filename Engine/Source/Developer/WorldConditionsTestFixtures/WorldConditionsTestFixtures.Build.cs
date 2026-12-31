using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// WorldConditions reflection test fixture module (Docs/Design/SmartObject section 2.7, SMO1). Owns a condition whose answer, caching and
// failures the tests choose, a schema, the owner of an expression, the context data types and the identity spec
// (WorldConditionsTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class WorldConditionsTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "WorldConditionsTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["WorldConditions"];
}
