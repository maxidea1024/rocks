using Rocks.Build;
using Rocks.Build.Rules;

// PolyteData module (Docs/Design/Polyte section 2.1, stage PY4): reads the cooked data of a Polyte mesh. It has the page, part and group
// tables (PolyteTables), the cluster page reader (PolytePageView) and the vertex value codec (PolyteVertexCodec). The asset check (Mesh),
// the encoder (PolyteBuild), the cook step (MeshTools) and the renderer all use it, and the renderer must not depend on Mesh.
public sealed class PolyteData : EngineModuleRules
{
    protected override string ModuleName => "PolyteData";

    protected override UnityMode Unity => UnityMode.On;

    // C++ and HLSL shared layout headers (Engine/Shaders/Shared): the Polyte page layout, which the page reader decodes.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => [context.PathInRoot("Engine/Shaders")];

    protected override string[] PublicDependencies => ["Core"];
}
