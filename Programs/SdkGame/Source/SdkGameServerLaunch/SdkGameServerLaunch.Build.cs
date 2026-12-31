using Rocks.Build;
using Rocks.Build.Rules;

// The executable of the Server target. It links the Server variant of the SDK.
public sealed class SdkGameServerLaunchModule : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "SdkGameServerLaunch",
        Kind = NativeModuleKind.Executable,
        ExecutableName = "SdkGameServer",
        Sources = context.Sources("Source/SdkGameServerLaunch"),
        PublicDependencies = ["DedicatedServer", "SdkGame", "Launch"],
        ModuleDirectory = "Source/SdkGameServerLaunch"
    };
}
