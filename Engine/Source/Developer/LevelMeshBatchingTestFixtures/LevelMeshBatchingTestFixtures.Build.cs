using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Level mesh batching reflection test fixture module (Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md section 16.43.6). Owns a reflected
// StaticMeshComponent subclass with an event handler and the identity spec (LevelMeshBatchingTestFixtures.rocksids.json). Only the
// EngineTests executable depends on it. Header only.
public sealed class LevelMeshBatchingTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "LevelMeshBatchingTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["WorldIntegration"];

    protected override bool HasSources => false;
}
