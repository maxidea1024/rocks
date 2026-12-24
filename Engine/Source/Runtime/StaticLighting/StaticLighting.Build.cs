using Rocks.Build;
using Rocks.Build.Rules;

// StaticLighting module (Docs/Design/Ignis section 14.6, stage IG1a): the runtime data of the Ignis static lighting baker without the
// World. It holds the light bake key hash (LightBakeKey), the baked data types (lightmap atlases, instance and light entries, the
// static shadow depth map and the volumetric lightmap), the per level asset LevelLightingData, the CPU decoding that mirrors the UE
// lightmap shaders (the reference of the renderer RS7e tests) and the lightmap texture settings rule. The baker (IgnisCore, IgnisWorker)
// links this module only; the World side registry is StaticLightingWorld. Generated headers are <StaticLighting/*.generated.h>,
// module registration is rocks::RegisterStaticLightingTypes, and the identity spec is StaticLighting.rocksids.json.
public sealed class StaticLighting : EngineModuleRules
{
    protected override string ModuleName => "StaticLighting";

    protected override UnityMode Unity => UnityMode.On;

    // Core: containers, results, math and Float3Packed. ObjectRuntime: reflection, object references and the struct reference array of
    // the atlases. AssetRuntime: the Asset base and BulkDataRef. Texture: the Texture2D the atlases reference and its settings enums.
    // GraphicsTypes: the PixelFormat numbers of the volumetric lightmap layers. CoreTypeBindings: reflection of the Vec4, IntVec3,
    // Box<double>, Mat4d, Guid and ContentHash fields. StaticLightingTypes: the bake settings snapshot of the header (bakedBackend,
    // bakedQuality, bakedSettings — section 14.8.1).
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "AssetRuntime", "Texture", "GraphicsTypes", "CoreTypeBindings", "StaticLightingTypes"];

    // ContentHashing: the engine content hash (BLAKE3) of the light bake key. Serialization: the byte format of LightingPart.
    protected override string[] PrivateDependencies => ["ContentHashing", "Serialization"];
}
