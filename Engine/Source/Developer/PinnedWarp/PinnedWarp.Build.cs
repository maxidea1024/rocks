using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

/// <summary>
/// The pinned software Direct3D device (WARP) of the renderer tests (Docs/Design/PinnedWarp.ko.md). Loads d3d10warp.dll of the Direct3DWarp
/// third-party library from the user store by full path before the first Direct3D device, so tests use the same version on every computer, and reports
/// which copy a process uses. The generated translation unit (<see cref="PinnedWarpSource"/>) holds the version, store directory, size and hash of the
/// manifest. Only test programs may use this module (policy check pinned-warp-use); it is a Developer module, so Release Game targets cannot reach it.
/// </summary>
public sealed class PinnedWarp : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PinnedWarp";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["ThirdPartyStore", "PlatformBase", "Core"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        bool windows = context.Platform == NativePlatform.Windows;
        string? hostKey = !windows ? null : context.Architecture == NativeArchitecture.Arm64 ? "windows-arm64" : "windows-x64";
        return base.Configure(context) with
        {
            Sources = [.. Directory.GetFiles(context.PathInRoot(backend), "*.cpp").Order(StringComparer.Ordinal),
                .. context.Sources($"{backend}/{(windows ? "Win64" : "Unsupported")}")],
            GeneratedSources = [new(PinnedWarpSource.FileName, PinnedWarpSource.Generate(context.RootDirectory, hostKey))]
        };
    }
}
