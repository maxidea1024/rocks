using Rocks.Build.Rules;

// V-HACD 4.1.0 (kmammou/v-hacd, BSD-3-Clause): approximate convex decomposition for the static mesh editor's Convex Decomposition tab
// (Docs/Design/MeshEditor section 16.3, stage MX8b). RocksConvexDecomposition.cpp is the only translation unit: it builds the header-only
// library without its own threads and turns C++ exceptions into an outcome value, so nothing throws into Rocks code. Consumers include
// RocksConvexDecomposition.h only. The ThirdParty.json in the same folder is the single source of sources, licenses, file hashes and
// traceable modifications.
public sealed class Vhacd : ThirdPartyModuleRules
{
    protected override string ModuleName => "Vhacd";
}
