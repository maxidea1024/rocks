using Rocks.Build;
using Rocks.Build.Rules;

// Plume runtime (Docs/Design/Plume/03-TermsAndModules.ko.md section 3.3, 05-ParametersAndData.ko.md section 5.8): the type registry,
// parameter stores and their bindings, the particle data sets (SoA double buffers, allocation policy, persistent ID tables). Later
// stages add the assets and the simulation. Engine layer module.
public sealed class Plume : EngineModuleRules
{
    protected override string ModuleName => "Plume";

    protected override UnityMode Unity => UnityMode.On;

    // Core for containers and results, ObjectRuntime for the object handles the parameter store slots hold, PlumeVm for the execution
    // binding types the particle sets build.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "PlumeVm"];
}
