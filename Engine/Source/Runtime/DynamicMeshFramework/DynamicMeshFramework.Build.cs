using Rocks.Build;
using Rocks.Build.Rules;

// Conversions between DynamicMesh and the other mesh forms of the engine (Docs/Design/DynamicMesh section 5.6.2, stage DM8d2): the source mesh of a
// static mesh asset (MeshSource) and the sections of a procedural mesh. The functions need no World and run on any thread. DynamicMeshComponent
// (chapter 6, stage DM9) is here too. The identity spec is DynamicMeshFramework.rocksids.json.
public sealed class DynamicMeshFramework : EngineModuleRules
{
    protected override string ModuleName => "DynamicMeshFramework";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // ObjectRuntime: the reflected types. ProceduralMesh: its sections and the collision base class. WorldIntegration: the scene mesh and MeshComponent.
    // PhysicsAssets: the simple collision shapes.
    protected override string[] PublicDependencies => ["DynamicMesh", "MeshSource", "ObjectRuntime", "PhysicsAssets", "ProceduralMesh", "WorldIntegration"];
}
