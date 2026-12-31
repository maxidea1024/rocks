using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Test support of game networking (Docs/Design/GameNetworking section 11.4, stages NW1 to NW4): a server and clients on the in-process memory network,
// driven by a virtual clock. Only test executables depend on it.
public sealed class NetTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "NetTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11).
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["NetSession"];
}
