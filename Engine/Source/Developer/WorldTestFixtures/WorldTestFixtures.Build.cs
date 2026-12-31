using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// World reflection test fixture module (Docs/Design/ReflectionFoundations.ko.md section 9.1, B8b). Owns the headers of types that derive from the World module's
// WorldOnly reflection classes (SaveActor, SaveComponent and the declared subobject fixture SubobjectActor) and the identity spec
// (WorldTestFixtures.rocksids.json). Only the EngineTests executable depends on it. Sources hold the module entry and the
// SubobjectActor defaults hook (its body needs the generated header).
public sealed class WorldTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "WorldTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    // Tags: TagFixture.h holds persisted Tag/TagSet fields (Docs/Design/TagDictionary.ko.md TD2b graph round trip).
    // AssetRuntime: InspectorPlatformFixture.h and SettingsEditorFixture.h hold per-platform values (Docs/Design/RocksStrata section 29, ST6d8).
    protected override string[] PublicDependencies => ["World", "Tags", "AssetRuntime"];
}
