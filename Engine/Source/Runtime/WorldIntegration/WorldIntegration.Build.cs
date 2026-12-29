using Rocks.Build;
using Rocks.Build.Rules;

// Components that reference assets, above World and the asset modules (Docs/Design/EngineRuntime section 3 and chapter 30, D2b): the mesh
// components (MeshComponent, StaticMeshComponent) and StaticMeshActor. World objects reference assets through SoftObjectRef (section 30.1 —
// World and asset objects live in different registries); mesh loading and RenderScene extraction come later. Textures/ converts cooked
// texture platform data into RenderBase cooked texture uploads (PlatformTextureSource) and owns one GPU texture per texture asset
// (TextureRenderCache — Docs/Design/RenderBase section 18.5 item 8, SM8). Generated headers are <WorldIntegration/<Folder>/<Type>.generated.h>, module registration is
// rocks::generated::WorldIntegration::RegisterModuleTypes (called by RegisterWorldIntegrationTypes, which also registers the World, Mesh and
// Material types), and the identity spec is WorldIntegration.rocksids.json.
public sealed class WorldIntegration : EngineModuleRules
{
    protected override string ModuleName => "WorldIntegration";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // World: the component and actor bases. Mesh: StaticMesh (the expected type of the mesh reference and the loaded mesh bounds).
    // Material: MaterialBase (the expected type of the material references). Texture: Texture and TexturePlatformData (the cooked data the
    // texture render cache uploads; AssetRuntime comes through it). RenderBase: the render lane, render handles and cooked texture uploads.
    // RenderData: the render mesh description the static mesh render cache builds (Docs/Design/Renderer section 23.7, RS0b4a).
    // EngineAssets: ComponentAssetLoader, the shared component asset load system (Docs/Design/EngineRuntime chapter 33) that requests the
    // static mesh and delivers its load copy. CurveAssets: the timeline track curves (inline values and curve asset soft references — Docs/Design/EngineRuntime chapter 32).
    // PhysicsAssets: PhysicalMaterial, read by the body material resolver (BodyMaterialResolverSubsystem) and the mesh load copy
    // (Docs/Design/PhysicsModule section 7.1.31, PH7a2). Animation and AnimationRuntime: the skeleton, the PoseSkeleton binding and the
    // skinning outputs of the skinned mesh components (Docs/Design/EngineRuntime chapter 38). AnimationGraph: the graph a skeletal mesh
    // component plays (Docs/Design/AnimationGraph chapter 15). Cloth: the cloth collision data the skinned
    // mesh load copy carries (Docs/Design/ClothSimulation section 13.3.14) and the runtime settings and solver iteration types the
    // public cloth interactors expose (section 13.6). StaticLightingWorld: the per-World baked lighting registry the render scene reads its
    // lightmaps from (Docs/Design/Renderer section 30.6.11); the volume lightmap header keeps VolumeLightmapKey values.
    // VirtualTextureTypes: RuntimeVirtualTexture, the asset a virtual texture volume component references (Docs/Design/VirtualTexture
    // section 5.2).
    // TextureStreaming and Task: TextureStreamer holds the residency planner, the mip transfer queue and the worker task of the running plan
    // (Docs/Design/TextureStreaming section 5.7.2).
    protected override string[] PublicDependencies => ["World", "Mesh", "Material", "Texture", "RenderBase", "RenderData", "CurveAssets", "EngineAssets", "PhysicsAssets", "Animation", "AnimationRuntime", "AnimationGraph", "Cloth", "StaticLightingWorld", "VirtualTextureTypes", "TextureStreaming", "Task"];

    // MaterialRuntime: the shared material artifact selection the render scene connection uses to find the engine default material bundle
    // while the project shaders come from the provider (Docs/Design/MaterialSystem section 11.6, MDS-3c). Not used by the public headers.
    // ContentHashing: the key that matches cooked spline mesh collision to its curve (Docs/Design/EngineRuntime section 46.6).
    protected override string[] PrivateDependencies => ["ContentHashing", "MaterialRuntime"];
}
