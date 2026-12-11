using Rocks.Build;
using Rocks.Build.Rules;

// Prefab archetypes (Docs/Design/Prefab, PF2 section 11.4): the representative asset PrefabAsset of a prefab package (the archetype
// body is a graph v2 value in a package bulk entry with its node info, type fingerprint tables and dependency fields), the prefab graph
// limits, the body encoding with its node set and node GUID rules, the node info check against the body NodeTable and the content
// revision hash. Spawn (PF3) lives here too. Mirrors the asset half of UE 5.8 packed level actors and blueprint component templates with
// Rocks names. Generated headers are <Prefab/<Header>.generated.h>, module registration is rocks::generated::Prefab::RegisterModuleTypes
// (called by RegisterPrefabTypes), and the identity spec is Prefab.rocksids.json.
public sealed class Prefab : EngineModuleRules
{
    protected override string ModuleName => "Prefab";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime for the reflected classes and references, ObjectSerialization for the graph limits and the NodeTable read, AssetRuntime
    // for the Asset base, BulkDataRef and the asset diagnostics, World for the Actor node rules and the reference row steps, WorldBody for
    // the shared body tables and encoding, ContentHashing for the override set hash input (HashPrefabOverrideSet takes a ContentHasher —
    // PF6 section 15.3) besides the subobject node GUID derivation and the content revision hash.
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "ObjectSerialization", "AssetRuntime", "World", "WorldBody", "ContentHashing"];

    // EngineAssets for the game world PrefabSubsystem that binds the engine AssetManager (PF5e3, like LevelLoader).
    protected override string[] PrivateDependencies => ["EngineAssets"];
}
