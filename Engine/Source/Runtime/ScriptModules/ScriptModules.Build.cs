using Rocks.Build;
using Rocks.Build.Rules;

// External Sparks modules (Docs/Design/SparksRelease.ko.md section 7): the module package file (`.sparkmod`), its signed envelope, and the
// engine subsystem that loads and unloads modules in a running game. Only targets whose ExternalModules policy is not Off may reach this
// module (section 6). Engine layer module.
public sealed class ScriptModules : EngineModuleRules
{
    protected override string ModuleName => "ScriptModules";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ScriptGame: the program inside a package (ScriptProgram) and the program host modules are added to. AssetRuntime: the shared signed
    // envelope and its trust types. Engine: ScriptModulesSubsystem is an engine subsystem. ScriptRuntime: the permissions of a module.
    protected override string[] PublicDependencies => ["Core", "AssetRuntime", "Crypto", "Engine", "ScriptGame", "ScriptRuntime"];

    // SparksVm: the interface hash of the bytecode modules. Config: the sparks.modules boot variable and console commands. ModuleLoader and
    // World: the module offers its subsystem in the engine subsystem catalog. ScriptWorld: the objects of a module that is being unloaded.
    protected override string[] PrivateDependencies => ["SparksVm", "Config", "ModuleLoader", "World", "ScriptWorld"];
}
