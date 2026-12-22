using Rocks.Build;
using Rocks.Build.Rules;

// IgnisCore module (Docs/Design/Ignis section 3.2): the World independent core of the Ignis static lighting baker. Stage IG1a adds the
// output encoding that turns baked values into the stored texel bytes and quantization ranges, ported from UE Lightmass
// (ConvertToLightSampleHelper, QuantizeLightSamples, the signed distance field shadow quantization, the sky occlusion encoding and the
// volumetric lightmap brick texel encoding). The decoding is in StaticLighting. Stage IG3c adds the BakeScene format (section 14.8.3):
// the bake input scene types, their validation and the chunked file with zstd bodies and a BLAKE3 revision, plus the diagnostic codes
// shared by the extraction and the worker. Stage IG4a5 adds the baked material surfaces (section 14.9.9): the channel types, their
// notation and the sampling functions. Later stages add work units, estimator definitions, post processing and the backend
// interface.
public sealed class IgnisCore : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IgnisCore";

    protected override UnityMode Unity => UnityMode.On;

    // Core: containers, results, math and Float3Packed. StaticLighting: the stored texel types, the lightmap constants, the SH
    // normalization scales the encoding shares with the decoding and the bake keys. StaticLightingTypes: the bake settings the scene
    // settings mirror and validate with. ObjectRuntime: the asset ids of meshes and materials in the scene.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "StaticLighting", "StaticLightingTypes"];

    // DeterministicMath: the estimator math that must give the same bits on every machine (section 14.10).
    // Serialization: the chunk value notation (ArchiveWriter and ArchiveReader). Compression: the zstd chunk bodies. ContentHashing: the
    // chunk hashes and the revision (BLAKE3).
    protected override string[] PrivateDependencies => ["DeterministicMath", "Serialization", "Compression", "ContentHashing"];
}
