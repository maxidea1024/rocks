using Rocks.Build;
using Rocks.Build.Rules;

// Asset runtime (Docs/Design/AssetSystem sections 5, 6, 10 and 11, stage A1): package format v1 (PackageWriter and PackageReader),
// Package and Asset reflection classes, bulk data references, the cooked manifest reader and the runtime loader with AssetManager.
// Knows nothing about Engine, World or graphics (EngineAssets connects AssetManager to the engine frame). Package, Asset and
// BulkDataRef are reflection types; generated headers are <AssetRuntime/<Type>.generated.h>, module registration is
// rocks::generated::AssetRuntime::RegisterModuleTypes, declared in <AssetRuntime/AssetRuntime.module.generated.h> and defined in
// the module generated source that the build compiles into this module (called by RegisterAssetRuntimeTypes), and the identity
// spec is AssetRuntime.rocksids.json. Crypto: the signed cooked manifest envelope (Docs/Design/ContentSigning.ko.md, stage A1f).
public sealed class AssetRuntime : EngineModuleRules
{
    protected override string ModuleName => "AssetRuntime";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["ObjectSerialization", "ObjectRuntime", "Serialization", "Task", "Crypto"];

    // Not used by the public headers, so dependents do not see them (Docs/Design/BuildTargets section 3.5 BS3b). Localization: the
    // culture checks of localized asset variants (LocalizedAssetCulture.h, Docs/Design/Localization section 6.5 LZ5d1 and LZ5d2a)
    // and the culture chain of the runtime variant table (LocalizedAssetRedirects.h, LZ5d3 - the header only forward-declares
    // CultureTag).
    protected override string[] PrivateDependencies => ["ContentHashing", "Compression", "Localization"];
}
