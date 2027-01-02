using Rocks.Build;
using Rocks.Build.Rules;

// Pose retarget tools (Docs/Design/PoseRetarget/06-ClipTools.ko.md): the counterpart of the UE IKRetargetBatchOperation. It retargets
// animation clips to another mesh and writes the result as new clip assets. The calculation (RetargetClip) knows no assets and runs on
// worker threads. Developer module: the editor and the clip-retarget commandlet link it.
public sealed class PoseRetargetTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PoseRetargetTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // PoseRetarget: the retarget that moves the pose. Animation, AnimationRuntime and Mesh: the clips, their evaluation and the two meshes.
    // AssetDatabase: the project whose clips are read and written. AssetRuntime: the diagnostics in the plan.
    protected override string[] PublicDependencies => ["PoseRetarget", "Animation", "AnimationRuntime", "AssetDatabase", "AssetRuntime", "Mesh"];

    // MeshSource: the vertices and skin weights that the Mesh alignment of a retarget pose measures.
    // Task and Progress: the clips of a group are computed on worker threads and reported to the caller.
    // AnimationTools: reading a child composition merged with its parent.
    protected override string[] PrivateDependencies => ["AnimationTools", "MeshSource", "Progress", "Task"];
}
