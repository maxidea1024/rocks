using Rocks.Build;
using Rocks.Build.Rules;

// Plant graph tools (Docs/Design/Foliage chapter 15): the plant skeleton and the operations of the graph nodes on it. Developer module: the
// editor and tool programs link it, game targets do not.
public sealed class PlantGraphTools : PluginModuleRules
{
    protected override string ModuleName => "PlantGraphTools";

    protected override UnityMode Unity => UnityMode.On;

    // PlantGraph: the settings of the nodes.
    protected override string[] PublicDependencies => ["Core", "PlantGraph"];
}
