using Rocks.Build;
using Rocks.Build.Rules;

// Control rig (Docs/Design/ControlRig): the counterpart of the UE ControlRig and RigVM runtime. A rig hierarchy holds bones, pivots, controls
// and curves; a graph program moves them. The module knows neither the World nor the editor. Generated headers are
// <ControlRig/*.generated.h> and the identity spec is ControlRig.rocksids.json.
public sealed class ControlRig : EngineModuleRules
{
    protected override string ModuleName => "ControlRig";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime and CoreTypeBindings: the reflected elements and controls. AssetRuntime: the Asset base of the rig. Localization: variable
    // tooltips. Curves: the curve inside an Evaluate Curve node. IkRig: the limb and chain solvers behind the IK nodes. Collision: the channels and
    // the query interface of the trace nodes.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime", "Localization", "NodeGraph", "Curves", "IkRig", "Collision"];
}
