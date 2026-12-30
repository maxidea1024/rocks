using Rocks.Build;
using Rocks.Build.Rules;

// Mesh build tools (Docs/Design/MeshAnimationAssets section 5.2, stage MA2a): BuildStaticMeshLod turns one LOD source mesh (MeshSource)
// with its build settings (Mesh MeshBuildSettings) and the material slot names into an in-memory render result (welded render vertices with
// position, normal, tangent, binormal sign, UV channels and linear colors, uint32 indices, sections and bounds) plus warnings. Stage MA2b2 (section
// 5.5.2) adds PackStaticMeshLod (cooked LOD chunk layout) and StaticMeshCookProcessor (nugget bucket "mesh").
// BuildSkinnedMeshLod (section 6.5, stage MA5a) extends the same stages for skinned meshes: reduced bone influences with the
// LOD bone map, required bones, inverse bind matrices from the mesh BoneHierarchy (Animation) and sparse morph target deltas.
// Tangents use MikkTSpace (Engine/Source/ThirdParty/MikkTSpace); this module defines the hook functions of its Rocks.patch (deterministic
// cos/acos and allocator hooks), so MikkTSpace headers stay private to this module (adapter approach).
// ImportSkeletalMesh (section 6.7.3, stage MA5b3) uses AnimationTools: the auxiliary skeleton output is filled by
// ImportSkeleton and missing bones are merged into an existing skeleton with MergeBonesIntoSkeleton.
// RegisterMeshTypeHooks (section 5.6, stage MA8) tags mesh packages with the vertex input types they use (MaterialSchema tag key and
// names) so the material cooker can derive material usage from the asset index.
public sealed class MeshTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MeshTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // PhysicsAssets: the physics asset cook processor (Docs/Design/PhysicsModule section 9.9.3, PH9e4 — cooked convex hulls).
    // TargetProfiles: the static mesh LOD groups (Docs/Design/MeshAnimationAssets section 5.8).
    // Task: background convex decomposition (Docs/Design/MeshEditor section 16.3) and parallel lightmap UV scale candidates.
    protected override string[] PublicDependencies => ["MeshSource", "Mesh", "Animation", "AnimationTools", "AssetRuntime", "AssetCooker", "AssetNugget", "Physics", "PhysicsAssets", "TargetProfiles", "Task"];

    // Cloth: the UE math formulas shared with the cloth solver (Cloth/ClothMath.h — Docs/Design/ClothSimulation section 9).
    // ContentHashing: lightmap UV layout raster cache keys, distance field input hash.
    // SpatialIndex: nearest rig vertices of the skin weight transfer (Docs/Design/MeshEditor section 11.3).
    // ModuleLoader: the mesh file reader registry is offered as a host service (Docs/Design/MeshEditor section 10.14).
    // Vhacd: convex decomposition of the static mesh editor (Docs/Design/MeshEditor section 16.3).
    // MeshRepresentation: the static mesh distance field; Material: blend mode and sidedness of its sections (Docs/Design/Renderer 37.5a).
    // AnimationRuntime: first frame of the bake pose clip on the mesh bones (Docs/Design/MeshAnimationAssets 6.8.7).
    // ImageCodec: decoded pixels of physical material masks (Docs/Design/PhysicsModule section 14.5).
    // Texture, TextureTools: height maps that displace a static mesh at build time (Docs/Design/Polyte section 9.8).
    // MeshReduction: static mesh LOD reduction and vertex cache order (Docs/Design/MeshAnimationAssets 5.7).
    protected override string[] PrivateDependencies => ["ModuleLoader", "AnimationRuntime", "DeterministicMath", "MikkTSpace", "MaterialSchema", "Config", "Cloth", "ContentHashing", "SpatialIndex", "MeshRepresentation", "Material", "MeshReduction", "PolyteBuild", "Texture", "TextureTools", "Vhacd", "ImageCodec"];
}
