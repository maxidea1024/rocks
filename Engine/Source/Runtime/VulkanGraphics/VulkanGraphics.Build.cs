using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

/// <summary>
/// Vulkan 1.1 graphics backend (Docs/Design/VulkanGraphics.ko.md). The common device sources live in Private/; Private/Win64 and
/// Private/Android hold the loader name, surface creation and host time domain. macOS uses Metal, so device creation there is
/// Unsupported (Private/Unsupported). The Vulkan loader is opened at run time through DynamicLibrary::OpenSystem (vulkan-1.dll,
/// libvulkan.so); nothing links the SDK import library (VK_NO_PROTOTYPES from the VulkanHeaders manifest).
/// </summary>
public sealed class VulkanGraphics : EngineModuleRules
{
    protected override string ModuleName => "VulkanGraphics";

    // Dedicated servers create no graphics device (Docs/Design/BuildTargets section 3.7).
    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Graphics"];

    // Vulkan headers are visible only to this module's sources (Docs/Design/BuildTargets section 3.5 BS3a).
    protected override string[] PrivateDependencies => ["VulkanHeaders", "ModuleLoader"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        string? platform = context.Platform switch
        {
            NativePlatform.Windows => "Win64",
            NativePlatform.Android => "Android",
            _ => null
        };
        // Private/*.cpp holds the entry point (VulkanGraphicsModule.cpp), so the Unsupported variant adds it explicitly.
        IReadOnlyList<string> sources = platform is null
            ? [ModuleEntrySource(context), .. context.Sources($"{backend}/Unsupported")]
            : [.. Directory.GetFiles(context.PathInRoot(backend), "*.cpp").Order(StringComparer.Ordinal),
                .. context.Sources($"{backend}/{platform}")];
        return base.Configure(context) with
        {
            Sources = sources,
            PrivateIncludeDirectories = [context.PathInRoot(backend)]
        };
    }
}
