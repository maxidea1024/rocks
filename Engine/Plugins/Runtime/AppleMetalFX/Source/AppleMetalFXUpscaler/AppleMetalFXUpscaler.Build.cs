using Rocks.Build;
using Rocks.Build.Rules;

// Apple MetalFX temporal upscaler adapter (Docs/Design/Renderer section 50.8b UP6). Links the MetalFX system framework (macOS 13 and
// later) and registers the MetalFx factory with the host services.
public sealed class AppleMetalFXUpscaler : PluginModuleRules
{
    protected override string ModuleName => "AppleMetalFXUpscaler";

    protected override string[] PublicDependencies => [];

    protected override string[] PrivateDependencies =>
        ["Renderer", "RenderGraph", "RenderBase", "Graphics", "ModuleLoader", "Core"];

    protected override IReadOnlyList<string> Frameworks(BuildContext context) =>
        context.Platform == NativePlatform.MacOS ? ["Foundation", "Metal", "MetalFX"] : [];
}
