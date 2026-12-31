using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Animation reflection test fixture module (Docs/Design/AnimationComposition section 8.8, ACM12c). Owns the header of the event settings the
// tests put into clip and composition events, and the identity spec (AnimationTestFixtures.rocksids.json). Only the EngineTests and
// EditorTests executables depend on it. Header only.
public sealed class AnimationTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "AnimationTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries;
    // the engine group of a test executable must not register them into every engine.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["Animation"];

    protected override bool HasSources => false;
}
