using Rocks.Build;
using Rocks.Build.Rules;

// PolyteBuild module (Docs/Design/Polyte sections 2.3 to 2.5, stage PY2): turns the triangles of one mesh into a hierarchy of small
// clusters whose groups are halved level by level, so that the renderer can pick a different detail for every part of the mesh without
// cracks. It also finds cuts through that hierarchy on the CPU: for trimming, for the fallback mesh and as the reference of the GPU culling.
// The module knows only vertices, sections and settings. Which mesh to build and where to store the result is decided by MeshTools.
public sealed class PolyteBuild : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PolyteBuild";

    protected override UnityMode Unity => UnityMode.On;

    // C++ and HLSL shared layout headers (Engine/Shaders/Shared): the Polyte page layout, which the encoder writes.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => [context.PathInRoot("Engine/Shaders")];

    // Task: the scheduler the groups of one level are shared with. PolyteData: the page table records of the encoder output.
    protected override string[] PublicDependencies => ["Core", "Task", "PolyteData"];

    // MeshReduction: triangle reduction, cluster building and grouping. RenderBase: LcgFractionStream, the random sequence of UE that keeps
    // the widened edges of foliage cards from looking alike. MeshRepresentation: the ray query of the source mesh that voxels are measured
    // with. DeterministicMath: the tangent angle and the size average of the automatic precision. PolyteData also has the vertex value codec
    // and the page reader, which the tests check the encoder with.
    protected override string[] PrivateDependencies => ["MeshReduction", "MeshRepresentation", "RenderBase", "DeterministicMath"];
}
