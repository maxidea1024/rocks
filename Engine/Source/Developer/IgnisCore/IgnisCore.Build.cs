using Rocks.Build;
using Rocks.Build.Rules;

// IgnisCore module (Docs/Design/Ignis section 3.2): the World independent core of the Ignis static lighting baker. Stage IG1a adds the
// output encoding that turns baked values into the stored texel bytes and quantization ranges, ported from UE Lightmass
// (ConvertToLightSampleHelper, QuantizeLightSamples, the signed distance field shadow quantization, the sky occlusion encoding and the
// volumetric lightmap brick texel encoding). The decoding is in StaticLighting. Later stages add the BakeScene format, work units,
// estimator definitions, post processing and the backend interface.
public sealed class IgnisCore : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IgnisCore";

    protected override UnityMode Unity => UnityMode.On;

    // Core: containers, results, math and Float3Packed. StaticLighting: the stored texel types, the lightmap constants and the SH
    // normalization scales the encoding shares with the decoding.
    protected override string[] PublicDependencies => ["Core", "StaticLighting"];
}
