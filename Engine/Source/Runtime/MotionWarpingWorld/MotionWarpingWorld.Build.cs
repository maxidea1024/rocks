using Rocks.Build;
using Rocks.Build.Rules;

// The component that warps the root motion of an Actor (Docs/Design/MotionWarping section 4.3), the counterpart of the UE
// UMotionWarpingComponent. MotionWarping itself knows no World so that predicted movement can call it on any thread; this module joins it to
// the World. Generated headers are <MotionWarpingWorld/*.generated.h> and the identity spec is MotionWarpingWorld.rocksids.json.
public sealed class MotionWarpingWorld : EngineModuleRules
{
    protected override string ModuleName => "MotionWarpingWorld";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // MotionWarping: the settings of a window. World: the component. WorldIntegration: the skeletal mesh whose playbacks it reads.
    protected override string[] PublicDependencies => ["Animation", "AnimationRuntime", "MotionWarping", "World", "WorldIntegration"];

    // Config: the console variables.
    protected override string[] PrivateDependencies => ["Config"];
}
