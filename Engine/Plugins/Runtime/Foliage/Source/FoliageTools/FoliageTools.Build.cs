using Rocks.Build;
using Rocks.Build.Rules;

// Foliage tools (Docs/Design/Foliage chapter 8): the editor and cook side of the Foliage plugin. Stage FL1a is the cook processor of the foliage
// types. Games carry only cooked data, so none of this is in the runtime Foliage module.
public sealed class FoliageTools : PluginModuleRules
{
    protected override string ModuleName => "FoliageTools";

    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base class. ObjectRuntime and World: the cell lookup finds and spawns cell actors.
    protected override string[] PublicDependencies => ["Core", "AssetCooker", "Foliage", "ObjectRuntime", "World"];

    // AssetDatabase: the index entry a processor reads. ModuleLoader: the module object. ProductCookProcessors: the registry of the
    // cook processors of plugins. TargetProfiles: the profile argument of the dependency rule.
    protected override string[] PrivateDependencies => ["AssetDatabase", "ModuleLoader", "ProductCookProcessors", "TargetProfiles"];
}
