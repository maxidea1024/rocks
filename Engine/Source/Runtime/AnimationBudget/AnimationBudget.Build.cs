using Rocks.Build;
using Rocks.Build.Rules;

// Animation budget (Docs/Design/AnimationBudget.ko.md): the counterpart of the UE AnimationBudgetAllocator plugin. It keeps the time spent on
// skeletal mesh poses inside a budget by evaluating less important meshes less often.
public sealed class AnimationBudget : EngineModuleRules
{
    protected override string ModuleName => "AnimationBudget";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];
}
