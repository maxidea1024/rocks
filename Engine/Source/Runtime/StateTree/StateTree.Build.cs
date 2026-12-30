using Rocks.Build;
using Rocks.Build.Rules;

// StateTree module (Docs/Design/StateTree, CR46): the UE StateTree counterpart. SR1a holds the asset (StateTree), its states, transitions
// and asset nodes (task, condition, evaluator), the runtime node bases, the compiler that turns an asset into an immutable StateTreeTemplate
// and the instance data layout. Generated headers are <StateTree/**/*.generated.h>, module registration is
// rocks::generated::StateTree::RegisterModuleTypes (called by RegisterStateTreeTypes), and the identity spec is StateTree.rocksids.json.
public sealed class StateTree : EngineModuleRules
{
    protected override string ModuleName => "StateTree";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected asset, state, transition and node classes and the PropertyBag parameter slot. CoreTypeBindings: vector,
    // transform and interval fields of the standard nodes. AssetRuntime: the Asset base. Curves and CurveAssets: the response curve of a
    // consideration.
    // Tags: the state tag (Docs/Design/StateTree section 1.2). PropertyBinding: the copy rules and copy ends of compiled bindings (section 7.7).
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "AssetRuntime", "Curves", "CurveAssets", "Tags", "PropertyBinding"];

    // Private only: the trace recorder (Docs/Design/StateTree section 14.5) writes records through TraceCapture and node values through
    // ReflectionText; the module entry registers the trace types with the host session (ModuleLoader).
    protected override string[] PrivateDependencies => ["ModuleLoader", "ReflectionText", "TraceCapture"];
}
