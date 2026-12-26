using Rocks.Build;
using Rocks.Build.Rules;

// Behavior tree debugging (Docs/Design/AiRuntime chapter 17): keeps the execution steps of running behavior trees in memory, checks
// breakpoints and walks through the recorded steps. The steps come from the Ai module (BehaviorTreeDebugSubsystem). Developer module: tools
// and tests link it, shipping runtime targets do not.
public sealed class BehaviorTreeDebug : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "BehaviorTreeDebug";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Ai: the steps and the observer appear in the public headers.
    protected override string[] PublicDependencies => ["Core", "Ai"];
}
