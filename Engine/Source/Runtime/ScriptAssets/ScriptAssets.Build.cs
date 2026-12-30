using Rocks.Build;
using Rocks.Build.Rules;

// Sparks asset bridge (Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md section 29.5 a1-D7): a script session extension that installs the
// `Asset` and `LoadRequest` host value kinds, the `Soft.Load` host language function and a runtime listener into the script runtime of
// one ScriptSession. Loads go through the AssetManager (expected type checked at load time), completion reaches the VM from the
// AssetManager Pump, and asset values stay resident while the session holds them (mark and sweep over the VM values). Engine layer
// module.
public sealed class ScriptAssets : EngineModuleRules
{
    protected override string ModuleName => "ScriptAssets";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, ScriptRuntime and SparksVm for the host value kinds and host call types, AssetRuntime for
    // the AssetManager requests and leases.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "AssetRuntime"];
}
