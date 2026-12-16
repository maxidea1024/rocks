using Rocks.Build;
using Rocks.Build.Rules;

// Cloth simulation solver (Docs/Design/ClothSimulation chapters 3 and 9). Stage CX3a (section 9.2): the particle solver skeleton —
// sim triangle lists, skinning, mass modes, kinematic particles, integration with damping and local damping, time dependent iterations,
// substeps and normals — ported from the UE 5.8 Chaos cloth legacy PBD evolution. Cloth/ClothMath.h holds the UE math formulas the
// cloth cook (MeshTools) shares. Mesh provides the cloth data types (ClothingData and its LODs); DeterministicMath the logarithm and
// exponential the damping formulas use.
public sealed class Cloth : EngineModuleRules
{
    protected override string ModuleName => "Cloth";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core", "Mesh", "DeterministicMath"];

    // PhysicsAssets: CX5a collision extraction reads physics asset body shapes (section 11.2.2).
    protected override string[] PrivateDependencies => ["PhysicsAssets"];
}
