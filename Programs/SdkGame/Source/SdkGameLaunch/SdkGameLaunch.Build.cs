using Rocks.Build;
using Rocks.Build.Rules;

// The executable of the Game target. The client modules are linked but not used: the test checks that the SDK carries them and that they link.
public sealed class SdkGameLaunchModule : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "SdkGameLaunch",
        Kind = NativeModuleKind.Executable,
        ExecutableName = "SdkGame",
        Sources = context.Sources("Source/SdkGameLaunch"),
        PublicDependencies =
        [
            "DedicatedServer", "SdkGame", "Launch", "EngineAudio", "PlatformWindow", "Renderer",
            context.Platform == NativePlatform.Windows ? "D3D12Graphics" : "MetalGraphics"
        ],
        ModuleDirectory = "Source/SdkGameLaunch"
    };
}
