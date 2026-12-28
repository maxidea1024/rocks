using Rocks.Build;
using Rocks.Build.Rules;

// Control rig (Docs/Design/ControlRig): the counterpart of the UE ControlRig and RigVM runtime. A rig hierarchy holds bones, pivots, controls
// and curves; a graph program moves them. The module knows neither the World nor the editor.
public sealed class ControlRig : EngineModuleRules
{
    protected override string ModuleName => "ControlRig";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "NodeGraph"];
}
