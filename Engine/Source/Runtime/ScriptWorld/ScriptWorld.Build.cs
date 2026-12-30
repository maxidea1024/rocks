using Rocks.Build;
using Rocks.Build.Rules;

// Sparks script world bridge (Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md section 14 EI3b1c): ties the script runtime (ScriptRuntime,
// which does not know World) to a World. It holds the scriptable component base (ScriptableComponent — the C++ base Sparks components
// derive from), the owner side script session (ScriptSession — the module list and the runtime bound to one World) and the World service
// (ScriptWorldSubsystem — finds the session through the outer subsystem lookup and fills the script engine stages). Generated headers are
// <ScriptWorld/<Header>.generated.h>, module registration is rocks::generated::ScriptWorld::RegisterModuleTypes (called by
// RegisterScriptWorldTypes), and the identity spec is ScriptWorld.rocksids.json. Engine layer module.
public sealed class ScriptWorld : EngineModuleRules
{
    protected override string ModuleName => "ScriptWorld";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "World", "ScriptRuntime", "SparksVm"];

    // ModuleLoader: the module start context whose services hold the World subsystem catalog the module offers its service to
    // (Docs/Design/ScriptRuntime/35-EI6f.ko.md section 32.93 f-D1).
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}
