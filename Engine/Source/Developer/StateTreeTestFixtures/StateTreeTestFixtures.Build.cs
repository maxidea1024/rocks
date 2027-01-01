using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// StateTree reflection test fixture module (Docs/Design/StateTree section 3.10, SR1a). Owns the test nodes (tasks, a condition and
// evaluators whose instance data, creation failure, null result and runtime node kind the tests choose), their runtime nodes, the instance
// data structs and the identity spec (StateTreeTestFixtures.rocksids.json). Only the EngineTests executable depends on it. Sources hold the
// module entry and the node bodies (InstanceDefaults needs the generated headers of the instance data structs).
public sealed class StateTreeTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "StateTreeTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["StateTree"];
}
