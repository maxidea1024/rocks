using Rocks.Build;
using Rocks.Build.Rules;

// The renderer (Docs/Design/Renderer chapter 22). Stage RS0a2a: the render mesh table, the render scene (scene change list apply order,
// previous transforms, world bounds, draw item key cache) and the renderer that applies frame packets per scene id. Stage RS0a2b: render
// views (matrices, frustum, View constants CPU values), the view history and visibility V1 (ParallelFor from Task). RenderData holds the
// value types the game lane sends; Graphics provides the cull mode in the draw item key; RendererShaders the View and Scene constant
// structs and slot declarations; RenderBase the frame slot range and the shared constant slot table the module registers into through
// the EngineShaderHost service (ModuleLoader start context). Stage RS0a2c: the GPU scene CPU part (row allocation, quarantine, wait
// list, entry packing, upload ranges) and the instance index batches. Later stages add the GPU buffers and the mesh passes (RenderGraph).
public sealed class Renderer : EngineModuleRules
{
    protected override string ModuleName => "Renderer";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["RenderData", "RendererShaders", "MaterialSchema", "MaterialRuntime", "ShaderCore", "RenderBase", "RenderGraph", "Graphics", "PolyteData", "Task", "Core"];

    // The module lifetime object registers the View and Scene shared constant slots (ModuleLoader start context); its RegisterSettings
    // registers the renderer CVars (Config).
    protected override string[] PrivateDependencies => ["ModuleLoader", "Config"];

    // C++ and HLSL shared layout headers (Engine/Shaders/Shared — the GPU Scene entry layout, Docs/Design/EngineShaders section 3.3): the
    // upload and the shaders use the same numbers, included as <Shared/GpuSceneLayout.h>.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => [context.PathInRoot("Engine/Shaders")];
}
