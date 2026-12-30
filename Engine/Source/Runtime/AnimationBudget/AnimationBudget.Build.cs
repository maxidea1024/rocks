using Rocks.Build;
using Rocks.Build.Rules;

// Animation budget (Docs/Design/AnimationBudget.ko.md): the counterpart of the UE AnimationBudgetAllocator plugin. It keeps the time spent on
// skeletal mesh poses inside a budget by evaluating less important meshes less often. Generated headers are <AnimationBudget/*.generated.h> and
// the identity spec is AnimationBudget.rocksids.json.
public sealed class AnimationBudget : EngineModuleRules
{
    protected override string ModuleName => "AnimationBudget";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: the subsystem. WorldIntegration: the skeletal mesh whose pose is budgeted.
    // ScriptWorld: the base of AnimationBudgetSystem, the World object that Sparks calls.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "World", "WorldIntegration", "ScriptWorld"];

    // Config: the console variables. Gameplay: where the players look from.
    // ModuleLoader: the module object offers AnimationBudgetSubsystem in the World subsystem catalog. TraceCapture: the counters.
    protected override string[] PrivateDependencies => ["Config", "Gameplay", "ModuleLoader", "TraceCapture"];
}
