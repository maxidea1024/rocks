using Rocks.Build;
using Rocks.Build.Rules;

// Control rig tools (Docs/Design/ControlRig section 8): the node graph domain "ControlRig" (schema, pin type table, the document node
// types made from the runtime node registry and the event and flow nodes), the document compiler that writes a rig program with located
// diagnostics, the cook processor and the import of bones and curves from a skeleton. Developer module: editor, cooker and tool programs
// link it, shipping runtime targets do not. Generated headers are <ControlRigTools/*.generated.h> and the identity spec is
// ControlRigTools.rocksids.json.
public sealed class ControlRigTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ControlRigTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ControlRig: the rig asset, runtime node types and the program format. NodeGraph: documents, schema and registry. ObjectRuntime and
    // CoreTypeBindings: the reflected properties of the event and flow nodes. AssetCooker: the rig cook processor. Animation: the skeleton the
    // bones are imported from.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "ControlRig", "NodeGraph", "Animation", "AssetCooker"];

    // ContentHashing: the program hash of the source map the editor matches with a running rig.
    protected override string[] PrivateDependencies => ["ContentHashing"];
}
