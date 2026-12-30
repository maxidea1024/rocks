using Rocks.Build;
using Rocks.Build.Rules;

// Sparks script runtime (Docs/Design/ScriptRuntime/README.ko.md, integration stage EI2): the engine host of the Sparks VM. It implements
// VmHost over an ObjectRegistry (Ref bank values are object handles, engine functions and fields are bound and called through
// reflection), registers Sparks classes as runtime types whose script fields live in the VM instance storage (external fields), and
// ties VM instances to engine object lifetime. Engine layer module.
public sealed class ScriptRuntime : EngineModuleRules
{
    protected override string ModuleName => "ScriptRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm"];

    // Class defaults record comparison (FindChangedFields — Docs/Design/ScriptRuntime/README.ko.md SR-D13), the math mirror type IDs
    // (CoreTypeBindings generated headers — section 12 EI2f4), and the script trace channel registered on the running trace session at module
    // startup (TraceCapture, ModuleLoader — section 16 g3).
    // Tags: the built-in Tag literal, Tag.Find and TagSet functions read the borrowed tag dictionary (section 22 a-D5).
    // ContentHashing: the hash of the code of a class (ClassCodeHash).
    // Localization: the built-in Loc literal provider, Text.Find and the VM Text values (section 23 b-D5 to b-D8).
    protected override string[] PrivateDependencies => ["ContentHashing", "ObjectSerialization", "CoreTypeBindings", "TraceCapture", "ModuleLoader", "Tags", "Localization"];
}
