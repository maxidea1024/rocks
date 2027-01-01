using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Gameplay state tree reflection test fixture module (Docs/Design/StateTree section 12.2, SR6a). Owns the nodes the GameplayStateTree tests put in
// trees: an AI task, an AI condition and a task that needs the World, with their runtime nodes and the identity spec
// (GameplayStateTreeTestFixtures.rocksids.json). Only the EngineTests executable depends on it. Header only.
public sealed class GameplayStateTreeTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "GameplayStateTreeTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["GameplayStateTree"];

    protected override bool HasSources => false;
}
