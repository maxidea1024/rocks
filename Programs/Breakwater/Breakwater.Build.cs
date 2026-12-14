using Rocks.Build;
using Rocks.Build.Rules;

public sealed class BreakwaterProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        return new()
        {
            Name = "Breakwater",
            ModuleDirectory = "Programs/Breakwater",
            Kind = NativeModuleKind.Executable,
            Sources = context.Sources("Programs/Breakwater/Private"),
            PublicDependencies =
            [
                "Launch", "HostConfig", "Engine", "EngineAssets", "Gameplay", "WorldIntegration",
                "PlatformWindow", "Collision", "Physics", "RenderBase", "RenderGraph", "Renderer",
                "RendererShaders", "D3D12Graphics", "UiRender", "ShaderCore", "Texture", "RasterCodec"
            ]
        };
    }
}
