using Rocks.Build;
using Rocks.Build.Rules;

// GameFeaturesCook module (Docs/Design/ModularGameplay section 6.3, stage MG6b): the cook processor of GameFeatureData. It checks the feature data before
// writing it, so a feature that cannot turn on stops the cook instead of the game. ProductCookProcessors registers the processor.
// Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class GameFeaturesCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "GameFeaturesCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetCooker: the cook processor base and the processor table in the public header.
    protected override string[] PublicDependencies => ["Core", "AssetCooker"];

    // GameFeatures: the data asset and its check. AssetDatabase: the index entry the processor reads the asset path from.
    protected override string[] PrivateDependencies => ["AssetDatabase", "GameFeatures", "ObjectRuntime"];
}
