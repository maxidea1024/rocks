using Rocks.Build;
using Rocks.Build.Rules;

// MeshRepresentation module (Docs/Design/Renderer section 37.5a, stage RD1): builds the simplified representations of a mesh that global
// illumination traces and lights. BuildMeshDistanceField turns the triangles of one LOD into a sparse signed distance field with mips. The
// closest point and ray queries come from a small BVH of this module instead of Embree, because the Embree library keeps process state and
// belongs to IgnisCpu alone. The module knows only triangles: which mesh, sections and materials to use is decided by MeshTools.
public sealed class MeshRepresentation : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshRepresentation";

    protected override UnityMode Unity => UnityMode.On;

    // Mesh: the cooked distance field layout (MeshDistanceFieldLayout.h). Task: the scheduler the bricks are shared with.
    protected override string[] PublicDependencies => ["Core", "Mesh", "Task"];

    // DeterministicMath: the ray directions. RenderBase: LcgFractionStream, the random sequence of UE that spreads the directions.
    protected override string[] PrivateDependencies => ["DeterministicMath", "RenderBase"];
}
