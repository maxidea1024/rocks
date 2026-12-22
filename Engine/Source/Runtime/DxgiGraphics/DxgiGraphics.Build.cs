using Rocks.Build;
using Rocks.Build.Rules;

// DXGI adapter helpers shared by the Direct3D 11 and Direct3D 12 backends (HDR output check, guaranteed resource size, swap chain
// color space and display). The adapter and swap chain parts are Windows only; other platforms build only the platform-neutral part.
public sealed class DxgiGraphics : EngineModuleRules
{
    protected override string ModuleName => "DxgiGraphics";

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
