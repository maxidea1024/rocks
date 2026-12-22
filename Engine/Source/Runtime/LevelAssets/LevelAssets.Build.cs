using Rocks.Build;
using Rocks.Build.Rules;

// Level package asset layer (Docs/Design/LevelPackage): the representative asset LevelAsset of a level package (the level body is a
// graph v2 value in a bulk entry, its type fingerprint tables and its dependency fields), the level graph limits, the level body encoding
// and the level wrappers of the shared WorldBody decode stages (BeginLevelBody, CommitLevelBody — root is the Level node), plus the level
// loader and the adopt step. The body tables, codec and decode stages themselves live in WorldBody (Docs/Design/Prefab section 11.2).
// Mirrors the asset half of UE 5.8 UWorld map packages with Rocks names. Generated headers are <LevelAssets/<Header>.generated.h>,
// module registration is rocks::generated::LevelAssets::RegisterModuleTypes (called by RegisterLevelAssetsTypes), and the identity spec is
// LevelAssets.rocksids.json.
public sealed class LevelAssets : EngineModuleRules
{
    protected override string ModuleName => "LevelAssets";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime for the reflected classes and references, ObjectSerialization for the graph stages in the public header,
    // AssetRuntime for the Asset base and BulkDataRef, World for LevelSaveConfig and the level types the body encoding reads, WorldBody for
    // the shared body tables, codec and decode stages, StaticLighting for the LevelLightingData type of the lightingData field (Ignis
    // section 14.6.7).
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "ObjectSerialization", "AssetRuntime", "World", "WorldBody", "StaticLighting"];

    // EngineAssets for the engine AssetManager the LevelLoader world subsystem binds to, Task for the worker validation, TraceCapture
    // for the load stage measurement (section 3.3) and ContentHashing for the level instance GUID derivation (Docs/Design/Prefab section
    // 16.42.3 I3).
    protected override string[] PrivateDependencies => ["EngineAssets", "Task", "TraceCapture", "ContentHashing"];
}
