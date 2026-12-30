using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateLaunchModule : ModuleRules
{
    // The executable of the Game target. The executable file keeps the project name (FoundationTemplate), not the module name.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "FoundationTemplateLaunch",
        Kind = NativeModuleKind.Executable,
        ExecutableName = "FoundationTemplate",
        Sources = context.Sources("Source/FoundationTemplateLaunch"),
        // Launch: the common entry point (crash reporting, command line capture, exit code).
        PublicDependencies = ["FoundationTemplate", "ObjectRuntime", "Launch"],
        ModuleDirectory = "Source/FoundationTemplateLaunch"
    };
}
