using Rocks.Build;
using Rocks.Build.Rules;

// World streaming runtime (Docs/Design/WorldStreaming chapter 4): picks the streaming cells around the streaming sources of a game world,
// orders them and moves them in and out of the world (UE UWorldPartitionSubsystem and UWorldPartitionStreamingPolicy). The cell data comes
// from LevelAssets, the sources and the map settings from World. Gameplay and component modules do not depend on this module; they offer
// sources through World.
public sealed class WorldStreaming : EngineModuleRules
{
    protected override string ModuleName => "WorldStreaming";

    protected override UnityMode Unity => UnityMode.On;

    // World: the settings, the sources and the layer states. LevelAssets: the cooked cell records and the cell limits.
    protected override string[] PublicDependencies => ["Core", "World", "LevelAssets"];
    // Engine: the blocking section around cells that are finished on the game thread. EngineAssets: finds that engine from a world.
    // TraceCapture: the streaming scopes, marks and counters.
    protected override string[] PrivateDependencies => ["Engine", "EngineAssets", "TraceCapture"];
}
