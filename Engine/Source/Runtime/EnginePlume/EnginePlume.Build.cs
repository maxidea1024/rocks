using Rocks.Build;
using Rocks.Build.Rules;

// Engine side of Plume (Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md, module table 03-TermsAndModules): the
// PlumeWorldSubsystem runs the system batches of one World in the Plume tick phases (UE FNiagaraWorldManager) and the shared runtime
// data turns a loaded PlumeSystem asset into simulation settings. Later stages add EffectComponent, the spawn helpers and the scene
// bridge. Runtime module: dedicated server hosts leave the subsystem out of their World subsystem list.
public sealed class EnginePlume : EngineModuleRules
{
    protected override string ModuleName => "EnginePlume";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: the WorldSubsystem base and tick functions. Plume: the simulation host, batches and asset classes. EngineAssets: the
    // ComponentAssetShared base of the shared runtime data and the ready notice.
    protected override string[] PublicDependencies => ["World", "Plume", "EngineAssets"];

    // AssetRuntime: the package bulk bytes of the compiled system. ObjectRuntime: resolving the asset objects of a lease.
    protected override string[] PrivateDependencies => ["AssetRuntime", "ObjectRuntime"];
}
