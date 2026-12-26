using Rocks.Build;
using Rocks.Build.Rules;

// Sparks literal dictionary export (Docs/Design/ScriptRuntime/24-EI5h.ko.md section 28.6, 25-EI4-Plan.ko.md section 29.34): writes
// the `*.sparkdict.json` file the Sparks compiler and language server check `Tag`, `Action`, `CVar` and `Asset` literals against,
// from the live tag dictionary, input action name dictionary, settings context and cooked manifest. Development module: Rocks Strata and the Sandbox `--export-sparks-dictionary` option call it;
// game targets do not.
public sealed class SparksDictionaryExport : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "SparksDictionaryExport";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Config", "Tags", "InputActions", "AssetRuntime"];

    // Projects: the enabled plugins whose Config folders hold tag and input action sources (Docs/Design/ModularGameplay section 6.1).
    protected override string[] PrivateDependencies => ["Projects"];
}
