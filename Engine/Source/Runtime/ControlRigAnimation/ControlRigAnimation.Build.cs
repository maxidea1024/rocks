using Rocks.Build;
using Rocks.Build.Rules;

// Control rigs in animation graphs and in the World (Docs/Design/ControlRig sections 11.7 to 11.9 and 12): the "Control Rig" pose node, the
// counterpart of the UE FAnimNode_ControlRig, the display of what its debug nodes draw, and ControlRigComponent, the counterpart of the UE
// UControlRigComponent. ControlRig itself knows neither graphs nor the World; this module joins them. Generated headers are <ControlRigAnimation/*.generated.h> and the identity spec is ControlRigAnimation.rocksids.json.
public sealed class ControlRigAnimation : EngineModuleRules
{
    protected override string ModuleName => "ControlRigAnimation";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationGraph: the node type and the weight input of its properties. ControlRig: the rig data the node asset carries. World and
    // WorldIntegration: the component and the components it moves.
    protected override string[] PublicDependencies => ["AnimationGraph", "ControlRig", "World", "WorldIntegration"];

    // AnimationRuntime: the pose and curves of a mesh. AssetRuntime and EngineAssets: loading the rig of the component. Config: the console
    // variables. ModuleLoader: the module lease held by graphs that use the node.
    protected override string[] PrivateDependencies => ["AnimationRuntime", "AssetRuntime", "Config", "EngineAssets", "ModuleLoader", "NodeGraph"];
}
