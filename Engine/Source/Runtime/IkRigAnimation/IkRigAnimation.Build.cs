using Rocks.Build;
using Rocks.Build.Rules;

// IK rig in animation graphs and game code (Docs/Design/IkRig sections 5.2 and 5.3): the "IK Rig" pose node and the component that
// gives it goals, the counterparts of the UE FAnimNode_IKRig and UIKRigComponent. IkRig itself knows neither graphs nor the World; this
// module joins them. Generated headers are <IkRigAnimation/*.generated.h> and the identity spec is IkRigAnimation.rocksids.json.
public sealed class IkRigAnimation : EngineModuleRules
{
    protected override string ModuleName => "IkRigAnimation";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationGraph: the node type and the weight input of its properties. IkRig: the goals. World and WorldIntegration: the component and
    // the skeletal mesh it gives goals to. AnimationRuntime: the bones SkeletonHierarchy reads.
    protected override string[] PublicDependencies => ["AnimationGraph", "AnimationRuntime", "IkRig", "World", "WorldIntegration"];

    // Config: the console variables. ModuleLoader: the module lease held by graphs that use the node.
    protected override string[] PrivateDependencies => ["Config", "ModuleLoader", "NodeGraph"];
}
