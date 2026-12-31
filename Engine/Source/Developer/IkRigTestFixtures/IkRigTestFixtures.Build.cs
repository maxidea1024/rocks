using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// IkRig reflection test fixture module (Docs/Design/IkRig section 5.5). Owns a solver definition written the way a game module would write
// one, and the identity spec (IkRigTestFixtures.rocksids.json). Only the EngineTests executable depends on it.
public sealed class IkRigTestFixtures : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IkRigTestFixtures";

    protected override bool TestOnly => true;

    // Test fixture: not started by phase (Docs/Design/ModuleLoader section 3.11). Tests register its types into their own registries.
    protected override LoadingPhase LoadingPhase => LoadingPhase.None;

    protected override string[] PublicDependencies => ["IkRig"];
}
