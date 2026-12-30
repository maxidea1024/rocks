using Rocks.Build;
using Rocks.Build.Rules;

// Animation debugging in a running game (Docs/Design/AnimationGraph section 20.5, stage AG8c): the Animation category of the gameplay debugger, which
// shows what the skeletal meshes of the viewed actor play. The module is separate so that WorldIntegration does not link the debugger, which brings
// Gameplay and InputActions with it. A program that wants the category links this module. It has no public headers.
public sealed class AnimationDebug : EngineModuleRules
{
    protected override string ModuleName => "AnimationDebug";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // GameplayDebugger: the category and its report. WorldIntegration: the text of what a component plays.
    protected override string[] PublicDependencies => ["GameplayDebugger", "WorldIntegration"];

    // ModuleLoader: the module object offers the category to the debugger.
    protected override string[] PrivateDependencies => ["ModuleLoader", "World"];
}
