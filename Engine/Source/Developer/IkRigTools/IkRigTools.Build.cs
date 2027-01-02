using Rocks.Build;
using Rocks.Build.Rules;

// IK rig tools (Docs/Design/IkRig/06-Editor.ko.md sections 6.4 and 6.5): the edits of an IK rig, the names and mirrors of its retarget
// chains, and the templates of known skeletons that set up a rig. Knows no screens and no undo history. Developer module: the editor and
// commandlets link it.
public sealed class IkRigTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IkRigTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // IkRig: the rig, its solvers and the bones of a mesh. ObjectRuntime: the fields of the solvers.
    protected override string[] PublicDependencies => ["IkRig", "ObjectRuntime"];
}
