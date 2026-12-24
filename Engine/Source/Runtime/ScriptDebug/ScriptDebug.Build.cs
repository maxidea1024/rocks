using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Game side of the Sparks debugger (Docs/Design/SparksDebugger.ko.md section 5, stage DB4): answers the debug adapter's requests, holds
// the game thread while a script is stopped, and names objects and worlds. Release targets do not link it.
public sealed class ScriptDebug : EngineModuleRules
{
    protected override string ModuleName => "ScriptDebug";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Starts with PlatformWindow (Default): a module must not start before a module it depends on (Docs/Design/ModuleLoader MD6).
    protected override LoadingPhase LoadingPhase => LoadingPhase.Default;

    // Engine: ScriptDebugSubsystem is an engine subsystem. SparksDebugLink and SparksVm: the controller holds the link server and the VM
    // debugger.
    protected override string[] PublicDependencies => ["Core", "Engine", "SparksDebugLink", "SparksVm"];

    // ScriptGame owns the script session that the subsystem debugs. ScriptRuntime and ObjectRuntime: object names and fields. World: the
    // world section of the variables view. Config: the script.debug boot variables. PlatformWindow: windows keep
    // answering the OS while a script is stopped.
    protected override string[] PrivateDependencies => ["Config", "CoreTypeBindings", "Localization", "MetaSchema", "ObjectRuntime", "PlatformWindow", "ReflectionText", "ScriptGame", "ScriptRuntime", "ScriptWorld", "Tags", "World"];
}
