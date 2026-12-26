using Rocks.Build;
using Rocks.Build.Rules;

// Procedural mesh module (Docs/Design/DynamicMesh chapters 3 and 4, stages DM2 to DM6): the counterpart of the UE ProceduralMeshComponent plugin.
// It holds the section values, the functions that build shapes, compute tangents and slice sections, and the component that collides (and from DM4
// on draws) with them. The functions need no World and run on any thread. The generated headers are <ProceduralMesh/*.generated.h>, the module registration is
// RegisterProceduralMeshTypes and the identity spec is ProceduralMesh.rocksids.json.
public sealed class ProceduralMesh : EngineModuleRules
{
    protected override string ModuleName => "ProceduralMesh";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // CoreTypeBindings: the vector and color fields of the section structs.
    // World, WorldIntegration: the base class MeshComponent of ProceduralMeshComponent.
    // ScriptWorld: the base of ProceduralMeshSystem, the World object that Sparks calls.
    protected override string[] PublicDependencies => ["ObjectRuntime", "CoreTypeBindings", "World", "WorldIntegration", "ScriptWorld"];

    // ModuleLoader: the module object offers ProceduralMeshCookSubsystem in the World subsystem catalog.
    // Physics, Task: collision shapes prepared on worker threads (stage DM6).
    protected override string[] PrivateDependencies => ["ModuleLoader", "Physics", "Task"];
}
