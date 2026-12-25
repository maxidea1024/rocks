using Rocks.Build.Rules;

// meshoptimizer 1.3 (zeux/meshoptimizer, MIT license): attribute-aware simplification with locked vertices, vertex cache and fetch order,
// cluster building and cluster grouping for the MeshReduction module (Docs/Design/Polyte section 2.1, decision PYD1). The library keeps its
// allocator functions in process-wide state, so only MeshReduction links it. The ThirdParty.json in the same folder is the single source of
// sources, licenses, file hashes and traceable modifications.
public sealed class MeshOptimizer : ThirdPartyModuleRules
{
    protected override string ModuleName => "MeshOptimizer";
}
