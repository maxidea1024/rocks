using Rocks.Build;
using Rocks.Build.Rules;

// The game module both targets link (Docs/Design/BuildTargets section 3.14): a map built in code with engine actors in it. EnginePlume and
// MotionWarpingWorld are engine runtime modules that only an SDK with the whole engine runtime carries.
public sealed class SdkGameModule : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "SdkGame",
        Sources = context.Sources("Source/SdkGame"),
        PublicIncludeDirectories = [context.PathInRoot("Source/SdkGame")],
        PublicDependencies = ["Gameplay"],
        PrivateDependencies = ["EnginePlume", "MotionWarpingWorld", "Navigation", "Physics", "World"],
        ModuleDirectory = "Source/SdkGame"
    };
}
