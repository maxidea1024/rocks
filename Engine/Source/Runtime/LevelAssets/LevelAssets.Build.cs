using Rocks.Build;
using Rocks.Build.Rules;

// Level package asset layer (Docs/Design/LevelPackage): the representative asset LevelAsset of a level package (the level body is a
// graph v2 value in a bulk entry, its type fingerprint tables and its dependency fields), and the level body decode stages that read a
// body into a registry (BeginLevelBody, ValidateLevelBody, CommitLevelBody) plus the table description of a body. Mirrors the asset
// half of UE 5.8 UWorld map packages with Rocks names. Generated headers are <LevelAssets/<Header>.generated.h>, module registration is
// rocks::generated::LevelAssets::RegisterModuleTypes (called by RegisterLevelAssetsTypes), and the identity spec is
// LevelAssets.rocksids.json.
public sealed class LevelAssets : EngineModuleRules
{
    protected override string ModuleName => "LevelAssets";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime for the reflected classes and references, ObjectSerialization for the graph stages in the public header,
    // AssetRuntime for the Asset base and BulkDataRef, World for LevelSaveConfig and the level types the body encoding reads.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "ObjectSerialization", "AssetRuntime", "World"];

    // Compression for the Zstd level body codec of cooked sidecar bodies (Docs/Design/LevelPackage section 2.6), EngineAssets for the
    // engine AssetManager the LevelLoader world subsystem binds to, Task for the worker validation and TraceCapture for the load stage
    // measurement (section 3.3).
    protected override string[] PrivateDependencies => ["Compression", "EngineAssets", "Task", "TraceCapture"];
}
