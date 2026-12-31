using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Web page engine on CEF (Chromium Embedded Framework), the counterpart of UE's WebBrowser module with CEF3
// (Docs/Design/UiToolkit/54-WebBrowser.ko.md). The module lifetime object puts the engine into the host's web::BrowserEngineRegistry service, so
// only the host module lists this module. libcef is opened from <executable directory>/Cef when the first page is created, never at startup.
// CEF is provided for Windows x64 and macOS arm64. On every other platform the module builds only its entry point and registers nothing.
public sealed class WebBrowserChromium : EngineModuleRules
{
    private static readonly string[] PlatformFolders = ["Win64", "Mac", "Unsupported"];

    protected override string ModuleName => "WebBrowserChromium";

    // Dedicated servers show no pages (Docs/Design/BuildTargets section 3.3).
    protected override ModuleType ModuleType => ModuleType.ClientOnly;

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // CEF puts about 400 MB of files next to the executable, and the SDK export has no rule for them yet (Docs/Design/BuildTargets section 3.14 BD55).
    protected override string? SdkExclusionReason(BuildContext context) => "the CEF files it needs next to the executable (about 400 MB) are not packaged yet";

    protected override string[] PublicDependencies => ["Core", "WebBrowser"];

    protected override string[] PrivateDependencies => ["Input", "ModuleLoader", "PlatformBase"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        bool windows = context.Platform == NativePlatform.Windows;
        bool mac = context.Platform == NativePlatform.MacOS;
        NativeModuleInput input = base.Configure(context);
        if (!windows && !mac)
        {
            return input with
            {
                Sources = [ModuleEntrySource(context), .. context.Sources($"{ModuleDirectory}/Private/Unsupported")]
            };
        }

        string platform = windows ? "Win64" : "Mac";
        return input with
        {
            Sources = input.Sources
                .Where(source => !PlatformFolders.Any(folder => folder != platform &&
                    source.Replace('\\', '/').Contains($"/Private/{folder}/", StringComparison.Ordinal)))
                .ToArray(),
            // ChromiumPlatformApi.h, the platform's way to include the CEF headers, is found through the platform folder.
            PrivateIncludeDirectories =
            [
                .. input.PrivateIncludeDirectories, context.PathInRoot($"{ModuleDirectory}/Private"),
                context.PathInRoot($"{ModuleDirectory}/Private/{platform}")
            ],
            PrivateDependencies = [.. input.PrivateDependencies, "Cef"],
            Frameworks = mac ? ["AppKit", "Foundation"] : []
        };
    }
}
