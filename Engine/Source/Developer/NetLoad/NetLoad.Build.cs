using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Load generation for game networking (Docs/Design/GameNetworking section 7.34, stage NW9a): a dedicated server engine with many replicated actors and
// store bots on the in-process memory network, driven by a virtual clock. Programs/NetBench prints what it measures and EngineTests runs small loads.
// The identity spec of the replicated types is NetLoad.rocksids.json.
public sealed class NetLoad : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "NetLoad";

    protected override bool TestOnly => true;

    // Not started by phase (Docs/Design/ModuleLoader section 3.11): the load registers its types into its own engine only.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["Gameplay", "NetGame", "NetSession"];

    // Config, Input, NetDiagnostics: the settings context of the server. ObjectSerialization: the level of the burst scene.
    protected override string[] PrivateDependencies => ["Config", "Engine", "Input", "NetBots", "NetDiagnostics", "NetReplication", "ObjectSerialization"];
}
