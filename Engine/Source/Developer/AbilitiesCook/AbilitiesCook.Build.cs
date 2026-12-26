using Rocks.Build;
using Rocks.Build.Rules;

// AbilitiesCook module (Docs/Design/Abilities sections 3.6, 8.5 and 11.2.1, stages AB2d3, AB3d, AB4a, AB4d, AB6a and AB10d): the cook processors of AbilityEffect,
// TagEffectTable, AbilityDefinition, AbilityInputMap, AbilityKit and AbilityCue. They check the asset with the same function
// that builds the runtime template, so an asset the game cannot use stops the cook instead of the game. ProductCookProcessors registers the processors
// and gives them the tag dictionary of the project. The type hook of AbilityCue writes its tag into the package tags, ProductAssetHooks registers it.
// Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class AbilitiesCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AbilitiesCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base and the processor table in the public header. AssetRuntime: the type hook table.
    protected override string[] PublicDependencies => ["Core", "AssetCooker", "AssetRuntime"];

    // Abilities and AbilityCues: the assets and their checks. AssetDatabase: the index entry the processors read the asset path from, and the index the cue
    // processor looks for equal tags in. AssetNugget: the cook key. Tags: the dictionary the tags of an asset are looked up in. TargetProfiles: whether the
    // profile shows anything.
    protected override string[] PrivateDependencies => ["Abilities", "AbilityCues", "AssetDatabase", "AssetNugget", "ObjectRuntime", "Tags", "TargetProfiles"];
}
