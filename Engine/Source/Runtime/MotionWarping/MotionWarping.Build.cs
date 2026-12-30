using Rocks.Build;
using Rocks.Build.Rules;

// Root motion warping (Docs/Design/MotionWarping): the counterpart of the UE MotionWarping plugin. It changes the root motion of animation
// composition windows so that an Actor arrives at a target. The functions of this module know no World, so predicted movement can call
// them on any thread. The settings of the windows are reflected structs that animation events hold; the module gives their rules to the
// animation validation while it is loaded. Generated headers are <MotionWarping/*.generated.h> and the identity spec is
// MotionWarping.rocksids.json.
public sealed class MotionWarping : EngineModuleRules
{
    protected override string ModuleName => "MotionWarping";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Animation", "AnimationRuntime", "CoreTypeBindings", "Curves"];
}
