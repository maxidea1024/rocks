using Rocks.Build.Rules;

// Recast, Detour and DetourCrowd 1.6.0 (recastnavigation, zlib license): navigation mesh generation, path queries and crowd simulation for
// the Navigation module (Docs/Design/Navigation, CR30, stages NV1 and NV7). 64 bit poly references (DT_POLYREF64) and the virtual query filter (DT_VIRTUAL_QUERYFILTER, decision
// ND10) for the library and its consumers. Rocks.patch adds the findPath heuristic scale, cost limit, accumulated path cost and the unprojected
// end (decisions ND4 and ND10). The ThirdParty.json in the same folder is the single
// source of sources, definitions, licenses, file hashes and traceable modifications.
public sealed class Recast : ThirdPartyModuleRules
{
    protected override string ModuleName => "Recast";
}
