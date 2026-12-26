using Rocks.Build;
using Rocks.Build.Rules;

// Source eval (Docs/Design/SparksRelease.ko.md section 8): compiles Sparks statements sent to a running game and runs them in its world.
// It links the Sparks compiler, so only targets whose ScriptEval policy allows it may reach this module (section 6). Engine layer module.
public sealed class ScriptEval : EngineModuleRules
{
    protected override string ModuleName => "ScriptEval";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Engine: ScriptEvalSubsystem is an engine subsystem. ScriptRuntime: the permissions of the sent code.
    protected override string[] PublicDependencies => ["Core", "Engine", "ScriptRuntime"];

    // SparksCompiler and SparksVm: compile the sent text against the declarations of the program. ScriptGame and ScriptWorld: the program
    // and the session that run it. ContentHashing: whether the declarations changed. Config: the sparks.eval variables and the console command. ModuleLoader and World: the module offers
    // its subsystem in the engine subsystem catalog.
    protected override string[] PrivateDependencies => ["SparksCompiler", "SparksVm", "ContentHashing", "Config", "ModuleLoader", "ScriptGame", "ScriptWorld", "World"];
}
