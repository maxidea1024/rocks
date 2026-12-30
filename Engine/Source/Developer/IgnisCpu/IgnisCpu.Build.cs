using Rocks.Build;
using Rocks.Build.Rules;

// IgnisCpu module (Docs/Design/Ignis section 14.10.11, stage IG5d): the CPU backend of the Ignis static lighting baker. It answers the ray
// queries of the IgnisCore path estimator with Embree and adds the samples of a work unit row by row. Embree stays private: no Embree type
// appears in the public headers, and this module is the only owner of the library (its thread and device state is process wide).
public sealed class IgnisCpu : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IgnisCpu";

    protected override UnityMode Unity => UnityMode.On;

    // IgnisCore: the backend contract, the bake scene and the estimator. Task: the scheduler the options carry (mesh BVHs are built with
    // ParallelFor). Core: containers and results.
    protected override string[] PublicDependencies => ["Core", "IgnisCore", "Task"];

    // Embree: BVH building and ray queries.
    protected override string[] PrivateDependencies => ["Embree"];
}
