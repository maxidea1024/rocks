using Rocks.Build;
using Rocks.Build.Rules;

// Sparks side of cooking levels and prefabs (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md section 32.129 and 54-EI11.ko.md, LevelPackage
// section 3.7): the Sparks class cook inputs and the asset-cook Sparks setup. The level and prefab modules do not depend on the script
// runtime, so this module implements their interface. Developer module: the editor and the commandlet host link it; game targets do not.
public sealed class ScriptLevelHooks : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ScriptLevelHooks";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // WorldBodyEditor: the class cook input interface. ScriptGame: the program host and the temporary registry binder that joins it.
    // AssetNugget: the cook key writer. ScriptAssets: the edit-mode asset lookup interface.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "WorldBodyEditor", "ScriptGame", "ScriptAssets", "AssetNugget", "SparksVm"];

    // SparksDictionaryExport: the tag and action sources the cook setup reads (the same as the editor shell). ScriptRuntime: the script
    // instance types. Config, Tags and InputActions: the cook link context. AssetDatabase: the authoring index the asset lookup reads.
    protected override string[] PrivateDependencies => ["AssetDatabase", "SparksDictionaryExport", "ScriptRuntime", "Config", "Tags", "InputActions"];
}
