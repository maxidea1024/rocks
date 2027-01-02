using Rocks.Build;
using Rocks.Build.Rules;

// Navigation module (Docs/Design/Navigation, CR30, stage NV1 and later): navigation mesh generation and queries over upstream Recast and
// Detour. NV1 is the World independent core: agent and generation settings, the tile build from world triangles (NavMeshBuilder), the
// NavMesh object and its synchronous queries (path, projection, raycast, random reachable point). Recast and Detour stay private: no
// Recast or Detour type appears in the public headers, and Rocks <-> Recast coordinate conversion (Recast = (-X, Z, -Y), origin
// relative float) happens only here. Generated headers are <Navigation/*.generated.h>, module registration is
// rocks::generated::Navigation::RegisterModuleTypes (called by RegisterNavigationTypes), and the identity spec is
// Navigation.rocksids.json.
public sealed class Navigation : EngineModuleRules
{
    protected override string ModuleName => "Navigation";

    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: reflection of the settings structs. CoreTypeBindings: the Vec3d mirror of the query extent.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "World"];

    // Recast: navigation mesh generation (Recast) and queries (Detour). Task: tiles built on worker threads (ParallelFor). Physics: convex and
    // triangle mesh surfaces for the geometry collection (ExtractBodyElementSurface). SpatialIndex: the nav element index (LooseOctree)
    // that finds the elements of a dirty tile. Compression: the stored tile surfaces (Docs/Design/Navigation section 14.3). ContentHashing: the build fingerprint of level navigation data (NavBuildFingerprint).
    // ModuleLoader: the module object offers its World subsystem in the World subsystem catalog (Docs/Design/EngineRuntime
    // chapter 40 ERD135). GameplayDebugger: the navmesh category (Docs/Design/GameplayDebugger section 4.5).
    // WorldIntegration: the level editor selection, which shows the link definitions of the selected actors (Docs/Design/Navigation
    // section 10.5).
    protected override string[] PrivateDependencies => ["Recast", "Compression", "Task", "Physics", "SpatialIndex", "ContentHashing", "ModuleLoader", "GameplayDebugger", "WorldIntegration"];
}
