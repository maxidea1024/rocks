using Rocks.Build;
using Rocks.Build.Rules;

// The renderer (Docs/Design/Renderer chapter 22). Stage RS0a2a: the render mesh table, the render scene (scene change list apply order,
// previous transforms, world bounds, draw item key cache) and the renderer that applies frame packets per scene id. RenderData holds the
// value types the game lane sends; Graphics provides the cull mode in the draw item key. Later stages add views, visibility, the GPU
// scene and the mesh passes (RenderBase, RenderGraph and RendererShaders).
public sealed class Renderer : EngineModuleRules
{
    protected override string ModuleName => "Renderer";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["RenderData", "Graphics", "Core"];
}
