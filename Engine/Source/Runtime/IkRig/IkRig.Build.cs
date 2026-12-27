using Rocks.Build;
using Rocks.Build.Rules;

// IK rig (Docs/Design/IkRig): the counterpart of the rig half of the UE IKRig plugin. It moves bones such as hands and feet to goals and lets
// the rest of the pose follow. The solvers know neither the World nor assets.
public sealed class IkRig : EngineModuleRules
{
    protected override string ModuleName => "IkRig";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];
}
