using Rocks.Build;
using Rocks.Build.Rules;

// Gameplay debugger module (Docs/Design/GameplayDebugger): the counterpart of the UE GameplayDebugger module. A key shows the state of the pawn the
// player looks at; each system adds a category that fills a report with lines and shapes. The debugger does not know the systems and it does not
// know the UI: it hands texts and lines to the debug sources of the World module.
public sealed class GameplayDebugger : EngineModuleRules
{
    protected override string ModuleName => "GameplayDebugger";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Input: a category names the keys it takes.
    protected override string[] PublicDependencies => ["Input", "World"];

    protected override string[] PrivateDependencies => ["Config", "Engine", "Gameplay", "InputActions"];
}
