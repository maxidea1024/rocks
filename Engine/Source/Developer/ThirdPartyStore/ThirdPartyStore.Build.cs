using Rocks.Build;
using Rocks.Build.Rules;

/// <summary>
/// Reads the user store that the bootstrap command fills with pinned prebuilt files (Rocks.Tooling.Common ThirdPartyStore): the store location, and
/// matching a stored file against the size and hash its manifest pins. Modules that open such files use it before they load them: ShaderToolLoader
/// (Docs/Design/ShaderSystem section 9) and PinnedWarp (Docs/Design/PinnedWarp.ko.md section 3). It never downloads or loads anything.
/// Platform implementations (the store location) are Private/Win64, Private/Mac and Private/Unsupported.
/// The class name differs from the module name because the rules assembly also uses the type Rocks.Tooling.Common.ThirdPartyStore.
/// </summary>
public sealed class ThirdPartyStoreModule : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ThirdPartyStore";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["PlatformBase", "Core"];

    protected override string[] PrivateDependencies => ["ContentHashing"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        string platform = context.Platform switch
        {
            NativePlatform.Windows => "Win64",
            NativePlatform.MacOS => "Mac",
            _ => "Unsupported"
        };
        return base.Configure(context) with
        {
            Sources = [.. Directory.GetFiles(context.PathInRoot(backend), "*.cpp").Order(StringComparer.Ordinal),
                .. context.Sources($"{backend}/{platform}")]
        };
    }
}
