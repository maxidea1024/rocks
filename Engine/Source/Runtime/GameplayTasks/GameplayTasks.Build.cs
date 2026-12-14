using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay task module (Docs/Design/AiRuntime chapter 7, CR31 AI3a): the UE GameplayTasks counterpart. Gameplay tasks are shared C++
// objects run by a GameplayTasksComponent that orders them by priority and claimed resources (GameplayResourceSet), and notifies their
// owner (the reflected IGameplayTaskOwner interface). Gameplay (AiController) and Ai (AI tasks) build on it; the ability system (CR45)
// will too. Generated headers are <GameplayTasks/**/*.generated.h>, module registration is
// rocks::generated::GameplayTasks::RegisterModuleTypes (called by RegisterGameplayTasksTypes), and the identity spec is
// GameplayTasks.rocksids.json.
public sealed class GameplayTasks : EngineModuleRules
{
    protected override string ModuleName => "GameplayTasks";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected owner interface, resource set and component. World: the component base and object access.
    protected override string[] PublicDependencies => ["ObjectRuntime", "World"];
}
