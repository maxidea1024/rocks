using Rocks.Build;
using Rocks.Build.Rules;

// The contract between the HLOD bake and the modules that take part in it (Docs/Design/Hlod sections 1.6 and 4.1): how a component becomes a
// bake source, and the table the converters are registered in. The bake itself is the HlodBuilder editor plugin. Engine modules such as the
// terrain editor cannot depend on a plugin, so the contract lives here. Developer module: editors and tool programs link it.
public sealed class HlodBuildInterface : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "HlodBuildInterface";

    protected override UnityMode Unity => UnityMode.On;

    // AssetDatabase: the open packages a converter reads meshes from. World: the components and the batching policy.
    protected override string[] PublicDependencies => ["Core", "AssetDatabase", "ObjectRuntime", "World"];

    // ModuleLoader: the converter table is offered as a host service (Docs/Design/Hlod section 1.6).
    protected override string[] PrivateDependencies => ["ModuleLoader"];
}
