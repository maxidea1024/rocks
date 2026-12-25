using Rocks.Build;
using Rocks.Build.Rules;

// Plume asset editing operations the editor and the cooker share (Docs/Design/Plume/03-TermsAndModules.ko.md section 3.3,
// Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md): the mesh renderer LOD value cache from the compiled static variables (PU7d1),
// the mesh flipbook list rebuild and the edit range rules (PU7d2). Developer module: the cooker and the editor link it, shipping runtime
// targets do not.
public sealed class PlumeTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Plume for the renderer properties and the compiled system data, ObjectRuntime for the Registry the flipbook list rebuild edits, both in
    // the public headers.
    protected override string[] PublicDependencies => ["Core", "Plume", "ObjectRuntime"];

    // Mesh for the static mesh LOD count the LOD range rule clamps to.
    protected override string[] PrivateDependencies => ["Mesh"];
}
