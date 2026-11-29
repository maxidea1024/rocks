using Rocks.Build;
using Rocks.Build.Rules;

// The renderer (Docs/Design/Renderer chapter 22). Stage RS0a2a: the render mesh table, the render scene (scene change list apply order,
// previous transforms, world bounds, draw item key cache) and the renderer that applies frame packets per scene id. Stage RS0a2b: render
// views (matrices, frustum, View constants CPU values), the view history and visibility V1 (ParallelFor from Task). RenderData holds the
// value types the game lane sends; Graphics provides the cull mode in the draw item key; RendererShaders the View and Scene constant
// structs and slot declarations; RenderBase the frame slot range and the shared constant slot table the module registers into through
// the EngineShaderHost service (ModuleLoader start context). Later stages add the GPU scene and the mesh passes (RenderGraph).
public sealed class Renderer : EngineModuleRules
{
    protected override string ModuleName => "Renderer";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["RenderData", "RendererShaders", "RenderBase", "Graphics", "Task", "Core"];

    // The module lifetime object registers the View and Scene shared constant slots (ModuleLoader start context).
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}
