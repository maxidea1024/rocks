using Rocks.Build;
using Rocks.Build.Rules;

// Sparks save bridge (Docs/Design/SaveGame.ko.md section 8): a script session extension that defines the `Saves` language functions
// (`New`, `Load`, `LoadOrNew`, `Save`, `SaveAndForget`, `Exists`, `Delete`, `List`) in the script runtime of one ScriptSession and keeps the
// save objects that scripts hold alive. Files are handled by the engine's SaveGameSubsystem. Engine layer module.
public sealed class ScriptSave : EngineModuleRules
{
    protected override string ModuleName => "ScriptSave";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, ScriptRuntime and SparksVm for the language function types, SaveGame for the save requests.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "SaveGame"];
}
