using Rocks.Build;
using Rocks.Build.Rules;

// Physics asset classes (Docs/Design/PhysicsModule section 7.1.31, stage PH7a2): PhysicalMaterial (UE UPhysicalMaterial — friction, static
// friction, restitution, density, mass power, combine modes, sleep thresholds, surface type) and its conversion to the body material value the
// physics scene takes (BodyMaterial — Collision). Split out of Physics so asset modules (Mesh) and asset command sessions reference physical
// materials without the physics engine (the same reason AudioAssets is its own module). The simple collision value types
// (SimpleCollision — UE FKAggregateGeom, Docs/Design/MeshAnimationAssets section 4.6/4.8) live here since PH9a (PhysicsModule section 9.2): the
// static mesh and the physics asset bodies both use them. PhysicsAsset (UE UPhysicsAsset — bone bodies, bone constraints, the collision
// disable table and physical animation profiles, section 9.3, stage PH9b) and its validation live here too. Runtime module: servers link it. Generated headers are
// <PhysicsAssets/*.generated.h>, module registration is rocks::generated::PhysicsAssets::RegisterModuleTypes (called by
// RegisterPhysicsAssetsTypes), and the identity spec is PhysicsAssets.rocksids.json.
public sealed class PhysicsAssets : EngineModuleRules
{
    protected override string ModuleName => "PhysicsAssets";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the Asset base class, packages, bulk data and asset diagnostics. Collision: CombineMode, BodyMaterial, CollisionEnabled,
    // BodySettings and the constraint value types with their validation. CoreTypeBindings: Vec3d, Rotator and Transform field mirrors.
    protected override string[] PublicDependencies => ["AssetRuntime", "Collision", "CoreTypeBindings"];
}
