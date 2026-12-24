using Rocks.Build;
using Rocks.Build.Rules;

// AbilitiesCook module (Docs/Design/Abilities section 3.6, stage AB2d3): the cook processor of AbilityEffect. It checks the effect with the same function
// that builds the runtime template, so an effect the game cannot apply stops the cook instead of the game. ProductCookProcessors registers the processor
// and gives it the tag dictionary of the project.
// Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class AbilitiesCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AbilitiesCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base and the processor table in the public header.
    protected override string[] PublicDependencies => ["Core", "AssetCooker"];

    // Abilities: the effect asset and its check. AssetDatabase: the index entry the processor reads the asset path from. AssetNugget: the cook key.
    // Tags: the dictionary the tags of an effect are looked up in.
    protected override string[] PrivateDependencies => ["Abilities", "AssetDatabase", "AssetNugget", "ObjectRuntime", "Tags"];
}
