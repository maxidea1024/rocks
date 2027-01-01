using Rocks.Build;
using Rocks.Build.Rules;

// Shared world value body layer (Docs/Design/Prefab section 11.2, Docs/Design/LevelPackage section 2): the graph v2 body that a
// representative asset (LevelAsset, PrefabAsset) carries as a value, its type fingerprint tables (WorldBodyType, WorldBodySubobject), the
// body codec, the table judgement, the encoding core and the decode stages (BeginWorldBody, ValidateWorldBody, CommitWorldBody). It does
// not depend on World so the level and prefab modules can both build on it. Generated headers are <WorldBody/<Header>.generated.h>,
// module registration is rocks::generated::WorldBody::RegisterModuleTypes (called by RegisterWorldBodyTypes), and the identity spec is
// WorldBody.rocksids.json.
public sealed class WorldBody : EngineModuleRules
{
    protected override string ModuleName => "WorldBody";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime for the reflected structs and references, ObjectSerialization for the graph stages in the public header,
    // AssetRuntime for the asset diagnostic codes and the soft reference values.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "ObjectSerialization", "AssetRuntime"];

    // Compression for the Zstd body codec, ContentHashing for the class fingerprints that carry the subobject identity.
    protected override string[] PrivateDependencies => ["Compression", "ContentHashing"];
}
