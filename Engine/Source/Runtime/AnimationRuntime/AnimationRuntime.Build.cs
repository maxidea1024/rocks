using Rocks.Build;
using Rocks.Build.Rules;

// Animation runtime (Docs/Design/AnimationRuntime, catalog CR19): evaluates bone poses from cooked skeletons, skinned meshes and clips.
// Stage AR1: the PoseSkeleton binding of a skinned mesh and its skeleton (mesh bones plus virtual bones, skeleton-to-mesh maps,
// reference pose, per-bone retarget modes, socket table), the per-LOD required bone lists and the Pose buffer with reference-pose and
// component-space fills. The functions are stateless and write caller-owned buffers, so worker threads can evaluate poses in parallel.
public sealed class AnimationRuntime : EngineModuleRules
{
    protected override string ModuleName => "AnimationRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Animation", "Mesh"];
}
