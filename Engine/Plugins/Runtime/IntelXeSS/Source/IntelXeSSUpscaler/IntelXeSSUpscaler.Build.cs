using Rocks.Build.Rules;

// Intel XeSS temporal upscaler adapter (Docs/Design/Renderer section 50.8 UP4d). Uses the XeSS SDK headers from the
// IntelXeSS third-party module (download origin — ThirdPartyBootstrap), opens libxess.dll at run time and registers the
// XeSS factory and the XeSS Vulkan extensions and features with the host services.
public sealed class IntelXeSSUpscaler : PluginModuleRules
{
    protected override string ModuleName => "IntelXeSSUpscaler";

    protected override string[] PublicDependencies => [];

    protected override string[] PrivateDependencies =>
        ["Renderer", "RenderGraph", "RenderBase", "Graphics", "ModuleLoader", "Core", "IntelXeSS", "VulkanHeaders"];
}
