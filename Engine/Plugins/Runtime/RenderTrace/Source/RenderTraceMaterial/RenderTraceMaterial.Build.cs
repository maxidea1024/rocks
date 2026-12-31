using Rocks.Build.Rules;

// Material node of the RenderTrace plugin (Docs/Design/MaterialSystem section 21.4, stage RT2): RenderTrace.PhysicalMaterialOutput, the
// counterpart of UMaterialExpressionPhysicalMaterialOutput. The module object registers the node with the material compiler while the module is
// started. UncookedOnly module: tools with editor data link it, cooked games do not (a cooked material has no graph).
public sealed class RenderTraceMaterial : PluginModuleRules
{
    protected override string ModuleName => "RenderTraceMaterial";

    // MaterialCompiler: the node module descriptor. MaterialSchema: the node definition and the asset reference value.
    protected override string[] PublicDependencies => ["Core", "MaterialCompiler", "MaterialSchema"];

    // ModuleLoader: the module lifetime object. NodeGraph: the dynamic pins.
    protected override string[] PrivateDependencies => ["ModuleLoader", "NodeGraph", "ObjectRuntime"];
}
