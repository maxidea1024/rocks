using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// PoseRetarget reflection test fixture module (Docs/Design/PoseRetarget section 5.6). Owns step definitions written the way a game module would
// write them, and the identity spec (PoseRetargetTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class PoseRetargetTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PoseRetargetTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["PoseRetarget"];
}
