using Rocks.Build;
using Rocks.Build.Rules;

// Editable triangle mesh (Docs/Design/DynamicMesh chapter 5, stage DM8): the counterpart of UE FDynamicMesh3. DynamicMesh keeps the vertices, edges
// and triangles with stable ids and their adjacency, and changes them in place. It depends on Core only, so worker threads and
// command line tools use it without a World. There are no reflection types.
public sealed class DynamicMesh : EngineModuleRules
{
    protected override string ModuleName => "DynamicMesh";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];
}
