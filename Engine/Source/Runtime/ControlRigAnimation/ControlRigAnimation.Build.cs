using Rocks.Build;
using Rocks.Build.Rules;

// Control rigs in animation graphs (Docs/Design/ControlRig sections 11.7 to 11.9): the "Control Rig" pose node, the counterpart of the UE
// FAnimNode_ControlRig, and the display of what its debug nodes draw. ControlRig itself knows neither graphs nor the World; this module joins
// them. Generated headers are <ControlRigAnimation/*.generated.h> and the identity spec is ControlRigAnimation.rocksids.json.
public sealed class ControlRigAnimation : EngineModuleRules
{
    protected override string ModuleName => "ControlRigAnimation";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationGraph: the node type and the weight input of its properties. ControlRig: the rig data the node asset carries.
    protected override string[] PublicDependencies => ["AnimationGraph", "ControlRig"];

    // AnimationRuntime: the pose and curves of a mesh. Config: the console variables. ModuleLoader: the module lease held by graphs that use
    // the node. World and WorldIntegration: the debug display of the skeletal meshes.
    protected override string[] PrivateDependencies => ["AnimationRuntime", "Config", "ModuleLoader", "NodeGraph", "World", "WorldIntegration"];
}
