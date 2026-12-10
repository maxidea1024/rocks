using Rocks.Build.Rules;

// Recast and Detour 1.6.0 (recastnavigation, zlib license): navigation mesh generation and path queries for the Navigation module
// (Docs/Design/Navigation, CR30, stage NV1). 64 bit poly references (DT_POLYREF64) for the library and its consumers. Rocks.patch adds the
// findPath heuristic scale and cost limit and the unprojected end (decision ND4). The ThirdParty.json in the same folder is the single
// source of sources, definitions, licenses, file hashes and traceable modifications.
public sealed class Recast : ThirdPartyModuleRules
{
    protected override string ModuleName => "Recast";
}
