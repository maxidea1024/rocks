using Rocks.Build;
using Rocks.Build.Rules;

// World streaming cell planning (Docs/Design/WorldStreaming sections 3.2 to 3.5): pure functions that turn the streaming descriptors of a
// level and its map settings into clusters, grid cells and layer combinations (UE GenerateObjectsClusters and URuntimePartitionLHGrid).
// The level cook processor calls them; editor views may too. Developer module: editors, cookers and tool programs link it.
public sealed class WorldStreamingEditor : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "WorldStreamingEditor";

    protected override UnityMode Unity => UnityMode.On;

    // World: the streaming settings and grids. LevelAssets: the descriptor rows, the layer type and the cell limits.
    protected override string[] PublicDependencies => ["Core", "World", "LevelAssets"];

    // ContentHashing: the stable ids of cells (DeriveGuid, Docs/Design/Hlod section 5.2).
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
