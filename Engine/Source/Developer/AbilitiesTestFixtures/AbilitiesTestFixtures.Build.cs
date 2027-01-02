using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Abilities reflection test fixture module (Docs/Design/Abilities section 11.4, AB1). Owns the attribute sets, rules, abilities and cue elements the ability system
// tests use and the identity spec (AbilitiesTestFixtures.rocksids.json). Only the EngineTests and EditorTests executables depend on it.
public sealed class AbilitiesTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AbilitiesTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["Abilities", "AbilityCues", "World", "WorldIntegration"];
}
