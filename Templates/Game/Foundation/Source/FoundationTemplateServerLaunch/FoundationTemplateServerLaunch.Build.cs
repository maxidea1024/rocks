using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateServerLaunchModule : ModuleRules
{
    // The executable of the Server target. The executable file is named like the target (FoundationTemplateServer), not the module.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "FoundationTemplateServerLaunch",
        Kind = NativeModuleKind.Executable,
        ExecutableName = "FoundationTemplateServer",
        Sources = context.Sources("Source/FoundationTemplateServerLaunch"),
        // Launch: the common entry point (crash reporting, command line capture, exit code).
        PublicDependencies = ["FoundationTemplate", "ObjectRuntime", "Launch"],
        ModuleDirectory = "Source/FoundationTemplateServerLaunch"
    };
}
