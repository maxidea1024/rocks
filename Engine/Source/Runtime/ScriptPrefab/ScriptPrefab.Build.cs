using Rocks.Build;
using Rocks.Build.Rules;

// Sparks prefab bridge (Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md section 29.21 b3-D1): a script session extension that defines the
// host engine function `World.Spawn(prefab, at)` on the World context type. The call turns the asset value into its lease through the
// ScriptAssets bridge, opens a spawn scope on the script runtime and spawns the prefab with the game World's PrefabSubsystem, so the new
// Actors' Awake and Enable run nested in the calling fragment. Engine layer module.
public sealed class ScriptPrefab : EngineModuleRules
{
    protected override string ModuleName => "ScriptPrefab";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension and the World context type, ScriptAssets for the asset value leases, ScriptRuntime and
    // SparksVm for the host function and host call types, Prefab for SpawnPrefab and the PrefabSubsystem, World and AssetRuntime for the
    // spawn arguments.
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "ScriptAssets", "AssetRuntime", "World", "Prefab"];
}
