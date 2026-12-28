using Rocks.Build;
using Rocks.Build.Rules;

// Pose retargeting in animation graphs (Docs/Design/PoseRetarget section 5.3): the "Pose Retarget" node, the counterpart of the UE
// FAnimNode_RetargetPoseFromMesh, and the component that gives it values. PoseRetarget itself knows neither graphs nor the World; this module joins them. Generated headers are
// <PoseRetargetAnimation/*.generated.h> and the identity spec is PoseRetargetAnimation.rocksids.json.
public sealed class PoseRetargetAnimation : EngineModuleRules
{
    protected override string ModuleName => "PoseRetargetAnimation";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AnimationGraph: the node type and its asset. PoseRetarget: the template the asset carries and the game values of the pins. World and
    // WorldIntegration: the component, the skeletal meshes it reads from and gives values to, and the pose of a mesh.
    protected override string[] PublicDependencies => ["AnimationGraph", "PoseRetarget", "World", "WorldIntegration"];

    // IkRigAnimation: the bone hierarchy of a mesh. AssetRuntime and EngineAssets: the loader of the component's retarget asset. Config: the
    // console variable. ModuleLoader: the module lease held by graphs that use the node.
    protected override string[] PrivateDependencies => ["AnimationRuntime", "AssetRuntime", "Config", "EngineAssets", "IkRigAnimation",
        "ModuleLoader", "NodeGraph"];
}
