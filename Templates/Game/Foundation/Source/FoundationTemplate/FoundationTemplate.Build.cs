using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateModule : ModuleRules
{
    // The game module: reflection types and module lifetime objects. The Game target links it into the FoundationTemplateLaunch
    // executable; the Editor target (FoundationTemplateEditor) builds it as a shared library that Rocks Strata loads.
    // Reflection headers are found by their ROCKS_CLASS markers (GameObject.h and GameHealthComponent.h); the generated header of
    // GameObject.h is <GameObject.generated.h>. World: GameHealthComponent is a World component that Rocks Strata shows in the Inspector.
    // The identity spec is FoundationTemplate.rocksids.json in ModuleDirectory (this folder).
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "FoundationTemplate",
        Sources = context.Sources("Source/FoundationTemplate"),
        PublicIncludeDirectories = [context.PathInRoot("Source/FoundationTemplate")],
        PublicDependencies = ["ObjectRuntime", "World"],
        ModuleDirectory = "Source/FoundationTemplate"
    };
}
