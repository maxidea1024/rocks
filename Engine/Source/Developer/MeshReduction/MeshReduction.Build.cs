using Rocks.Build;
using Rocks.Build.Rules;

// MeshReduction module (Docs/Design/Polyte section 2.1, stage PY1): the only user of the MeshOptimizer library. It offers attribute-aware
// triangle reduction with locked vertices, cluster building, cluster grouping, and triangle and vertex order for the GPU caches. MeshTools
// uses it for reduced LODs, and PolyteBuild for the cluster hierarchy. The module knows only positions, float attributes and indices.
public sealed class MeshReduction : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshReduction";

    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // MeshOptimizer: its headers stay private to this module (adapter approach).
    protected override string[] PrivateDependencies => ["MeshOptimizer"];
}
