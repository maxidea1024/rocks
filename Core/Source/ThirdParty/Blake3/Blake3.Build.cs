using Rocks.Build.Rules;

// BLAKE3 1.8.9 official C implementation (CC0-1.0, also Apache-2.0 / Apache-2.0 WITH LLVM-exception). Engine content hashing (ContentHashing module —
// Docs/Design/ContentHash.ko.md CH3). The SIMD kernels are the upstream intrinsics files, patched with their ISA target pragmas (Rocks.patch — CH4).
// The ThirdParty.json and Rocks.patch in the same folder are the single source of sources, definitions, licenses, file hashes and traceable modifications.
public sealed class Blake3 : ThirdPartyModuleRules
{
    protected override string ModuleName => "Blake3";
}
