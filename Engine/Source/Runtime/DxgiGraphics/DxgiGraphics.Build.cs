using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// DXGI adapter helpers shared by the Direct3D 11 and Direct3D 12 backends (HDR output check, guaranteed resource size, swap chain
// color space and display). The adapter and swap chain parts are Windows only; other platforms build only the platform-neutral part.
public sealed class DxgiGraphics : EngineModuleRules
{
    protected override string ModuleName => "DxgiGraphics";

    // Dedicated servers create no graphics device (Docs/Design/BuildTargets section 3.7).
    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Graphics"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string sources = $"{ModuleDirectory}/Private";
        bool windows = context.Platform == NativePlatform.Windows;
        return new()
        {
            Name = ModuleName,
            Type = ModuleType,
            ModuleDirectory = ModuleDirectory,
            Unity = UnityFor(context),
            UnityExclude = UnityExclude(context),
            Sources = windows ? context.Sources($"{sources}/Common", $"{sources}/Win64") : context.Sources($"{sources}/Common"),
            PublicIncludeDirectories = [context.PathInRoot($"{ModuleDirectory}/Public")],
            PublicDependencies = PublicDependencies,
            SystemLibraries = windows ? ["dxgi", "user32"] : []
        };
    }
}
