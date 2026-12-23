using Rocks.Build;
using Rocks.Build.Rules;

// IgnisRunner module (Docs/Design/Ignis section 14.10.12, stage IG5e): the body of the static lighting bake worker. It reads a bake scene
// file, splits the lightmaps into work units, resumes the finished unit files, computes the rest with a backend and writes the result and
// diagnostic files. The worker program (Programs/IgnisWorker) calls it. It must not depend on the World or the editor modules.
public sealed class IgnisRunner : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IgnisRunner";

    protected override UnityMode Unity => UnityMode.On;

    // IgnisCore: the backend kind and the exit codes in the public headers. Progress: the command progress options and the task handle.
    protected override string[] PublicDependencies => ["Core", "IgnisCore", "Progress"];

    // IgnisCpu: the CPU backend. Task: the scheduler that splits the rows. ContentHashing: the denoiser identity hash. Localization: the
    // progress title. OpenImageDenoise: the default denoiser (section 14.15.6); only this module calls it.
    protected override string[] PrivateDependencies => ["IgnisCpu", "Task", "ContentHashing", "Localization", "OpenImageDenoise"];
}
