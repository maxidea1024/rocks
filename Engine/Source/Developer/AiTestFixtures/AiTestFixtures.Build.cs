using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// AI reflection test fixture module (Docs/Design/AiRuntime section 3.9, AI2a). Owns the behavior tree test nodes (a task, a decorator, a
// service and a composite whose memory size, alignment, abort ability and creation failure the tests choose), their runtime nodes and the
// identity spec (AiTestFixtures.rocksids.json). Only the EngineTests executable depends on it. Header only.
public sealed class AiTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AiTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["Ai"];

    protected override bool HasSources => false;
}
