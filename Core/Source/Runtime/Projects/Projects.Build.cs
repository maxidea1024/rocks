using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Project files (UE Projects counterpart, Docs/Design/RocksStrata section 30): finding the engine folder, resolving the project
// folder of a host (`<Name>.rocksproject`), reading project and plugin descriptors and resolving the enabled plugins. Launch opens
// the project of an application before any module starts, so this module stays a light boot module (Core and PlatformBase only).
public sealed class Projects : CoreModuleRules
{
    protected override string ModuleName => "Projects";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "PlatformBase"];

    // Boot module: in the link closure of Launch, so it starts with the boot module set.
    protected override LoadingPhase LoadingPhase => LoadingPhase.EarliestPossible;
}
