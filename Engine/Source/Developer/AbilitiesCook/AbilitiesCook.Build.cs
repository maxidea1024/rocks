using Rocks.Build;
using Rocks.Build.Rules;

// AbilitiesCook module (Docs/Design/Abilities section 3.6, stages AB2d3, AB3d, AB4a and AB4d): the cook processors of AbilityEffect, TagEffectTable, AbilityDefinition and
// AbilityInputMap. They check the asset with the same function
// that builds the runtime template, so an asset the game cannot use stops the cook instead of the game. ProductCookProcessors registers the processors
// and gives them the tag dictionary of the project.
// Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class AbilitiesCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AbilitiesCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base and the processor table in the public header.
    protected override string[] PublicDependencies => ["Core", "AssetCooker"];

    // Abilities: the assets and their checks. AssetDatabase: the index entry the processors read the asset path from. AssetNugget: the cook key.
    // Tags: the dictionary the tags of an asset are looked up in.
    protected override string[] PrivateDependencies => ["Abilities", "AssetDatabase", "AssetNugget", "ObjectRuntime", "Tags"];
}
