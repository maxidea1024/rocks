using Rocks.Build;
using Rocks.Build.Rules;

// Plume VM (Docs/Design/Plume/07-PlumeVm.ko.md sections 7.9 to 7.15): the data parallel bytecode format, assembler, load time verifier and
// interpreter (scalar, SSE2 4 wide, AVX2 8 wide, NEON 4 wide) that run Plume particle scripts over SoA data sets. Engine layer module.
public sealed class PlumeVm : EngineModuleRules
{
    protected override string ModuleName => "PlumeVm";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3). The interpreter
    // translation units define the kernel attribute macro before their first include, so they stay out of the unity groups (section 6.1).
    protected override UnityMode Unity => UnityMode.On;

    // Core for containers, results and the CPU feature query. The public execution header only forward declares WorkerScheduler, so Task (the
    // parallel chunk execution) is private.
    protected override string[] PublicDependencies => ["Core"];

    protected override string[] PrivateDependencies => ["Task"];
}
