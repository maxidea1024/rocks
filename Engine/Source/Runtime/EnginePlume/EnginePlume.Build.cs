using Rocks.Build;
using Rocks.Build.Rules;

// Engine side of Plume (Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md, module table 03-TermsAndModules): the
// PlumeWorldSubsystem runs the system batches of one World in the Plume tick phases (UE FNiagaraWorldManager) and the shared runtime
// data turns a loaded PlumeSystem asset into simulation settings. EffectComponent (PU5h3) plays a system on a scene
// component; later stages add the spawn helpers and the scene bridge. Runtime module: the module start offers the subsystem to the World
// subsystem catalog, so only targets that load this module get it. Client targets link it at PU6; the dedicated server target must
// not link it (PUD159), so its worlds have no subsystem and effects stay inactive.
public sealed class EnginePlume : EngineModuleRules
{
    protected override string ModuleName => "EnginePlume";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: the WorldSubsystem base and tick functions. Plume: the simulation host, batches and asset classes. EngineAssets: the
    // ComponentAssetShared base of the shared runtime data and the ready notice. Mesh: the public StaticMeshPort header holds
    // SoftObjectRef<StaticMesh> fields (PU8g3b). WorldIntegration: the public SkeletalMeshPort header holds a
    // ClassRef<SkinnedMeshComponent> field (PU8g4b — UE OptionalComponentClass); it also brings AnimationRuntime, whose PoseSkeleton,
    // skinning matrices and CPU skinning the skeletal mesh port reads. ScriptWorld: the ScriptWorldSystem base of PlumeCollectionSystem, the
    // World object Sparks calls for parameter collection values (PU11a2).
    protected override string[] PublicDependencies =>
        ["World", "Plume", "EngineAssets", "Mesh", "WorldIntegration", "ScriptWorld"];

    // AssetRuntime: the package bulk bytes of the compiled system. ObjectRuntime: resolving the asset objects of a lease. ModuleLoader: the
    // module start context that finds the World subsystem catalog. Mesh: the StaticMesh render data bounds the mesh renderer bounds lookup
    // reads and the expected type of static mesh user object overrides. Material and Texture: the expected types of material and texture
    // user object overrides. Gameplay: the local player controllers and CameraDirector the CameraPort reads (PU8g1). The static mesh
    // components, instanced static mesh components and StaticMeshActor the StaticMeshPort finds its mesh on come from the public
    // WorldIntegration dependency (WorldIntegration does not reference EnginePlume).
    protected override string[] PrivateDependencies =>
        ["AssetRuntime", "ObjectRuntime", "ModuleLoader", "Material", "Texture", "Gameplay"];
}
