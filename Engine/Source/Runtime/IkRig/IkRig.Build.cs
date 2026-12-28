using Rocks.Build;
using Rocks.Build.Rules;

// IK rig (Docs/Design/IkRig): the counterpart of the rig half of the UE IKRig plugin. It moves bones such as hands and feet to goals and lets
// the rest of the pose follow. The IkRig asset lists goals and solvers; a template, a binding per mesh and a runner per character carry them
// to run time. The solvers know neither the World nor assets. Generated headers are <IkRig/*.generated.h> and the identity spec is
// IkRig.rocksids.json.
public sealed class IkRig : EngineModuleRules
{
    protected override string ModuleName => "IkRig";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime and CoreTypeBindings: the reflected solver settings and definitions (Vec3, Name). AssetRuntime: the Asset base of the rig.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime"];
}
