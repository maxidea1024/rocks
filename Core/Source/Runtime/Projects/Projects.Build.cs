using Rocks.Build;
using Rocks.Build.Descriptors;
using Rocks.Build.Rules;

// Project files (UE Projects counterpart, Docs/Design/RocksStrata section 30): finding and resolving the project folder of a host
// (`<Name>.rocksproject`) and reading the project descriptor. Launch resolves the project argument of an application that opens a
// project before any module starts, so this module stays a light boot module (Core and PlatformBase only).
public sealed class Projects : CoreModuleRules
{
    protected override string ModuleName => "Projects";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "PlatformBase"];

    // Boot module: in the link closure of Launch, so it starts with the boot module set.
    protected override LoadingPhase LoadingPhase => LoadingPhase.EarliestPossible;
}
