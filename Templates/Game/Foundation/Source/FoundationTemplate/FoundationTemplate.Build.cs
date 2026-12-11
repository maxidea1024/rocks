using Rocks.Build;
using Rocks.Build.Rules;

public sealed class FoundationTemplateModule : ModuleRules
{
    // The game module: reflection types and module lifetime objects. The Game target links it into the FoundationTemplateLaunch
    // executable; the Editor target (FoundationTemplateEditor) builds it as a shared library that Rocks Strata loads.
    // Opens the reflection header GameObject.h with the include spelling "GameObject.h". The generated header is <GameObject.generated.h>.
    // The identity spec is FoundationTemplate.rocksids.json in ModuleDirectory (this folder).
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "FoundationTemplate",
        Sources = context.Sources("Source/FoundationTemplate"),
        PublicIncludeDirectories = [context.PathInRoot("Source/FoundationTemplate")],
        PublicDependencies = ["ObjectRuntime"],
        ModuleDirectory = "Source/FoundationTemplate"
    };
}
