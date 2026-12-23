using Rocks.Build;
using Rocks.Build.Rules;

// World streaming runtime (Docs/Design/WorldStreaming chapter 4): picks the streaming cells around the streaming sources of a game world,
// orders them and moves them in and out of the world (UE UWorldPartitionSubsystem and UWorldPartitionStreamingPolicy). The cell data comes
// from LevelAssets, the sources and the map settings from World. Gameplay and component modules do not depend on this module; they offer
// sources through World. StreamingSourceComponent lives here because it will ask the subsystem whether its cells are ready (WS6). Generated headers are
// <WorldStreaming/*.generated.h>, module registration is rocks::generated::WorldStreaming::RegisterModuleTypes (called by
// RegisterWorldStreamingTypes), and the identity spec is WorldStreaming.rocksids.json.
public sealed class WorldStreaming : EngineModuleRules
{
    protected override string ModuleName => "WorldStreaming";

    protected override UnityMode Unity => UnityMode.On;

    // World: the settings, the sources and the layer states. LevelAssets: the cooked cell records and the cell limits. ObjectRuntime and
    // CoreTypeBindings: the reflected component and its Name fields.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "CoreTypeBindings", "World", "LevelAssets"];
    // Engine: the blocking section around cells that are finished on the game thread. EngineAssets: finds that engine from a world.
    // TraceCapture: the streaming scopes, marks and counters.
    protected override string[] PrivateDependencies => ["Engine", "EngineAssets", "TraceCapture"];
}
