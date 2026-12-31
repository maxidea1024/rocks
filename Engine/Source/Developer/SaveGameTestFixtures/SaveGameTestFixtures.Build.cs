using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Save game reflection test fixture module (Docs/Design/SaveGame.ko.md, SV2). Owns the save classes the tests store and load, and the
// identity spec (SaveGameTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class SaveGameTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "SaveGameTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["SaveGame"];
}
