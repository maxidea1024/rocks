using Rocks.Build;
using Rocks.Build.Rules;

// Sparks input bridge (Docs/Design/ScriptRuntime/20-EI5c.ko.md section 24.5 c2-D5): a script session extension that installs the
// `InputAction` literal provider, the `InputAction.Value` host language function and the InputAction host value kind into the script
// runtime of one ScriptSession. Action literals resolve through the action name dictionary (InputActions, usually
// GameInstance::ActionNames()), and `Value` reads the action state of the PlayerController that owns or controls the calling script
// instance. Engine layer module.
public sealed class ScriptInput : EngineModuleRules
{
    protected override string ModuleName => "ScriptInput";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, ScriptRuntime and SparksVm for the provider and host call types, InputActions for the action
    // name dictionary, Gameplay (with World) for the PlayerController and Pawn lookups.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "InputActions", "World", "Gameplay", "AssetRuntime", "ScriptAssets"];
}
