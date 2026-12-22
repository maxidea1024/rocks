using Rocks.Build;
using Rocks.Build.Rules;

// Sparks side of the level package hooks (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.129, LevelPackage section 3.7 LP8):
// the temporary registry binder that lets level cooking, duplication and Tryout adoption make Sparks class objects, the Sparks class
// cook key source and the asset-cook Sparks setup. The level modules do not depend on the script runtime, so this module implements
// their interfaces. Developer module: the editor, the Tryout session and the commandlet host link it; game targets do not.
public sealed class ScriptLevelHooks : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ScriptLevelHooks";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // LevelAssetsEditor: the binder and key source interfaces. ScriptGame: the program host the binder joins. AssetNugget: the cook key
    // writer. AssetRuntime: the type hook table the binder is registered in. ScriptAssets: the edit-mode asset lookup interface.
    protected override string[] PublicDependencies => ["Core", "LevelAssetsEditor", "ScriptGame", "ScriptWorld", "ScriptRuntime", "AssetNugget", "AssetRuntime", "ScriptAssets"];

    // LevelAssets: the LevelAsset type the binder extension is registered under. SparksDictionaryExport: the tag and action sources the
    // cook setup reads (the same as the editor shell). SparksVm: the bytecode module classes and references. World: the Tryout World the
    // binder borrows. Config, Tags and InputActions: the cook link context. AssetDatabase: the authoring index the asset lookup reads.
    protected override string[] PrivateDependencies => ["AssetDatabase", "LevelAssets", "SparksDictionaryExport", "SparksVm", "World", "Config", "Tags", "InputActions"];
}
