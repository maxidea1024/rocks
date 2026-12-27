using Rocks.Build;
using Rocks.Build.Rules;

// Pose retargeting (Docs/Design/PoseRetarget): the counterpart of the IK Retargeter half of the UE IKRig plugin. It moves the pose of one
// skeleton to another one whose proportions and bone names differ. A template, a binding per pair of meshes and a runner per character carry
// the settings to run time. Assets describe retargets (PoseRetarget, RetargetStepDefinition) and BuildRetargetTemplate turns one into a
// template. The steps know neither the World nor assets. Generated headers are <PoseRetarget/*.generated.h> and the identity
// spec is PoseRetarget.rocksids.json.
public sealed class PoseRetarget : EngineModuleRules
{
    protected override string ModuleName => "PoseRetarget";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // IkRig: the bone chains of a rig, the hierarchy and the pose the steps move. AssetRuntime: the PoseRetarget asset.
    // ObjectRuntime and CoreTypeBindings: the reflected settings.
    protected override string[] PublicDependencies => ["IkRig", "AssetRuntime", "ObjectRuntime", "CoreTypeBindings"];

    // ObjectSerialization and ReflectionText: a profile writes its values, stored as text, into a copy of a step definition.
    protected override string[] PrivateDependencies => ["ObjectSerialization", "ReflectionText"];
}
