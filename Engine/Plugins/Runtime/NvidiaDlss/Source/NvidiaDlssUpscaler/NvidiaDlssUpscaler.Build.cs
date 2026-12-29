using Rocks.Build;
using Rocks.Build.Rules;

// NVIDIA DLSS temporal upscaler adapter (Docs/Design/Renderer section 50.7 UP3d). Links the NGX SDK from the NvidiaDlss
// third-party module (download origin — ThirdPartyBootstrap) and registers the Dlss factory and the NGX Vulkan
// extensions with the host services.
public sealed class NvidiaDlssUpscaler : PluginModuleRules
{
    protected override string ModuleName => "NvidiaDlssUpscaler";

    protected override string[] PublicDependencies => [];

    protected override string[] PrivateDependencies =>
        ["Renderer", "RenderGraph", "RenderBase", "Graphics", "ModuleLoader", "Config", "Core", "NvidiaDlss", "VulkanHeaders"];

    // version.dll reads the file version of nvngx_dlss.dll (Renderer section 50.8a).
    public override NativeModuleInput Configure(BuildContext context) => base.Configure(context) with
    {
        SystemLibraries = context.Platform == NativePlatform.Windows ? ["version"] : []
    };
}
