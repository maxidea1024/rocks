using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Inspector gallery objects (Docs/Design/RocksStrata section 29, ST6e2 - UE UPropertyEditorTestObject): an actor and a component whose reflected
// fields cover every Inspector row kind (basic values, math types, containers, optional and instanced shapes, references, edit conditions and
// units). The Inspector module shows them in the tool parts gallery page on its own world and type registry.
public sealed class InspectorGallery : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "InspectorGallery";

    // Gallery objects: not started by phase (Docs/Design/ModuleLoader section 3.11). The gallery scene registers the types into its own registry,
    // so the class picker and the Add Component list of the shell never show them.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["World"];
}
