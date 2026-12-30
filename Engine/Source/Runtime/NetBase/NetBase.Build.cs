using Rocks.Build;
using Rocks.Build.Rules;

// Base types of game networking (Docs/Design/GameNetworking section 2.1, stage NW1): network addresses, the bit packed reader and writer, tick
// and revision numbers, the statistics registry, blocks and publisher, and the allocator of the network modules. Depends on Core layer modules
// only, so tool programs such as the matchmaking server use it without the engine.
public sealed class NetBase : EngineModuleRules
{
    protected override string ModuleName => "NetBase";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // The statistics publisher feeds trace counters; public headers only forward declare them. The job runner marks its jobs as worker tasks.
    protected override string[] PrivateDependencies => ["Task", "TraceCapture"];
}
