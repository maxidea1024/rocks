using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// ScriptWorld reflection test fixture module (Docs/Design/ScriptRuntime/15-EI3f.ko.md section 19.16). Owns the world systems Sparks tests
// reach with World.System<T>(), an actor base that such a system calls back, and the identity spec (ScriptWorldTestFixtures.rocksids.json).
// Only the EngineTests executable depends on it.
public sealed class ScriptWorldTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "ScriptWorldTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["ScriptWorld", "World", "ObjectRuntime"];
}
