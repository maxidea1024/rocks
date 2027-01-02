#include <Renderer/RendererSettings.h>

#include "PostDepthOfFieldCVars.h"
#include "PostBloomCVars.h"
#include "DisplayOutputCVars.h"
#include "FrameGenerationCVars.h"
#include "PostColorCVars.h"
#include "PostAntiAliasingCVars.h"
#include "PostLensCVars.h"
#include "PostMotionBlurCVars.h"
#include "CustomDepthCVars.h"
#include "ReflectionMixingCVars.h"
#include "RendererSystemCVars.h"
#include "PostMaterialCVars.h"
#include "TextureStreamingCVars.h"

#include <Base/NumericLimits.h>
#include <Config/CVar.h>
#include <Config/CVarGroup.h>
#include <Renderer/GpuScene.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <Shared/GpuSceneLayout.h>

namespace rocks::render {

namespace renderer_settings_detail {

constinit cvar::BootCVar<int32> GpuSceneMaxInstancesVar =
    cvar::Boot("render.gpu_scene.max_instances", static_cast<int32>(DefaultGpuSceneMaxInstances))
        .Help("Maximum GPU Scene instance rows per scene (12 float4 each). The device typed buffer "
              "limit can lower it further.")
        .Range(1, static_cast<int32>(MaxGpuSceneInstancesSetting));

constinit cvar::BootCVar<int32> DepthPrepassVar =
    cvar::Boot("render.depth_prepass", 1)
        .Help("Draw a depth prepass before the base pass (1) or let the base pass write depth "
              "(0).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> DBufferDecalsVar =
    cvar::Boot("render.dbuffer", 1)
        .Help("Allow DBuffer decals (1): Forward+ views always draw a depth prepass so decals that "
              "write base color, normal or roughness can be applied in the base pass. 0 leaves "
              "those decals out of Forward+ views (UE r.DBuffer).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> ToonProfileResolutionVar =
    cvar::Boot("render.toon.profile_resolution", 64)
        .Help("Width of the toon profile atlas: samples per ramp and size of the ramp offset and "
              "hatching pattern tiles. Rounded up to 64, 128 or 256.")
        .Range(64, 256);

constinit cvar::BootCVar<int32> SpecularProfileResolutionVar =
    cvar::Boot("render.material.specular_profile_resolution", 64)
        .Help("Width of the specular profile atlas: samples per angle and per roughness. Rounded "
              "up to 64, 128 or 256.")
        .Range(64, 256);

constinit cvar::BootCVar<int32> ToonUnifiedDiffuseVar =
    cvar::Boot("render.toon.unified_diffuse", 0)
        .Help("Deferred views gather every light on a toon surface first and read the diffuse ramp "
              "once (1), so the steps of several lights do not overlap. 0 reads the ramp for each "
              "light.")
        .Range(0, 1);

constinit cvar::BootCVar<int32> ToonReflectionQuantizationVar =
    cvar::Boot("render.toon.reflection_quantization", 0)
        .Help("Deferred views split the sky and capture reflections of toon surfaces into the "
              "steps set by the toon profile (1). 0 keeps them smooth.")
        .Range(0, 1);

constinit cvar::BootCVar<int32> LayeredSurfaceStorageVar =
    cvar::Boot("render.layered.storage", 1)
        .Help("How Deferred views store surfaces when the cooked shaders have both forms: 1 keeps "
              "layered surface data of varying size per pixel, 0 keeps the GBuffer. When only one "
              "form was cooked that form is used (UE r.Substrate.GBufferFormat).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> SupportPrimitiveAlphaHoldoutVar =
    cvar::Boot("render.deferred.support_primitive_alpha_holdout", 0)
        .Help("Let primitives marked as holdout cut out the scene (1): in views that propagate "
              "alpha their pixels write black with the background alpha, so the output alpha "
              "shows them as transparent (UE r.Deferred.SupportPrimitiveAlphaHoldout).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> MsaaCountVar =
    cvar::Boot("render.msaa_count", 1)
        .Help("MSAA samples of Forward+ main views: 1, 2 or 4. The device can lower it; Deferred "
              "and capture views use 1 sample.")
        .Range(1, static_cast<int32>(RendererMaxMsaaSampleCount))
        .Validate([](const int32& value) noexcept -> StringView {
            return IsRendererMsaaSampleCount(static_cast<uint32>(value))
                       ? StringView()
                       : StringView("MSAA sample count must be 1, 2 or 4");
        });

constinit cvar::BootCVar<int32> RenderPathVar =
    cvar::Boot("render.path", static_cast<int32>(RenderPath::ForwardPlus))
        .Help("Render path of the host scene views: Forward+ (0) or Deferred (1).")
        .Range(static_cast<int32>(RenderPath::ForwardPlus),
               static_cast<int32>(RenderPath::Deferred));

constinit CVar<float> ScreenPercentageVar =
    cvar::Var("render.screen_percentage", 0.0f)
        .Help("Screen percentage of the host scene views: 0 picks it from the display resolution, "
              "a positive value renders at that percent of the output size (1 to 400).")
        .Range(0.0f, 400.0f);

constinit CVar<int32> TemporalUpsamplingVar =
    cvar::Var("render.temporal_aa.upsampling", 1)
        .Help("Temporal AA of the host scene views: upsample to the output size (1) or filter at "
              "the render size and spatially upscale after tone mapping (0).")
        .Range(0, 1);

constinit CVar<int32> TemporalUpscalerVar =
    cvar::Var("render.temporal_upscaler", 0)
        .Help("Temporal upscaler of the host scene views when anti-aliasing is temporal AA: "
              "built-in (0), FSR (1), DLSS (2), XeSS (3) or MetalFX (4). An unavailable upscaler "
              "falls back to the built-in temporal AA with one warning per view.")
        .Range(0, 4);

constinit CVar<int32> UpscalerQualityVar =
    cvar::Var("render.upscaler_quality", 0)
        .Help("Quality mode of the selected temporal upscaler: custom screen percentage (0), "
              "native AA (1), quality (2), balanced (3), performance (4) or ultra performance (5).")
        .Range(0, 5);

constinit CVar<float> FsrSharpnessVar =
    cvar::Var("render.fsr.sharpness", 0.0f)
        .Help("FSR sharpening (RCAS) strength from 0 to 1; 0 turns it off and leaves only the tone "
              "map sharpen (UE r.FidelityFX.FSR3.Sharpness).")
        .Range(0.0f, 1.0f);

constinit CVar<int32> DlssModelVar =
    cvar::Var("render.dlss.model", 0)
        .Help("Model of the DLSS temporal upscaler: chosen by the SDK for each quality mode (0), K "
              "(1), L (2) or M (3). L and M cost more on GeForce RTX 20 and 30 cards. A change "
              "starts a new history.")
        .Range(0, 3);

constinit CVar<int32> PropagateAlphaVar =
    cvar::Var("render.post_processing.propagate_alpha", 0)
        .Help("Carry the scene color alpha (background visibility: 0 where opaque geometry "
              "covers the pixel, 1 where it is empty) through temporal AA, tone mapping, FXAA "
              "and upscaling into the output alpha (1); the output alpha is 1 otherwise (0).")
        .Range(0, 1);

constinit CVar<int32> QuantizationDitherBitsVar =
    cvar::Var("render.post_processing.quantization_dither_bits", 0)
        .Help("Bits per channel that the display quantization dither assumes: 0 uses the display "
              "format, larger values weaken the dither (UE "
              "r.BackbufferQuantizationDitheringOverride).")
        .Range(0, MaxPostQuantizationDitherBits);

constinit CVar<float> SubsurfaceTransmittanceDistanceVar =
    cvar::Var("render.subsurface.transmittance_distance", DefaultSubsurfaceTransmittanceDistance)
        .Help("Distance in meters at which the Subsurface shading model's subsurface color is the "
              "light transmittance (UE r.SSS.SubSurfaceColorAsTansmittanceAtDistance).")
        .Range(MinSubsurfaceTransmittanceDistance, MaxSubsurfaceTransmittanceDistance);

constinit CVar<int32> SubsurfaceEnableVar =
    cvar::Var("render.subsurface.enable", 1)
        .Help("Screen space subsurface scattering of SubsurfaceProfile pixels in Deferred views: "
              "on (1) or off (0) (UE r.SubsurfaceScattering).")
        .Range(0, 1);

constinit CVar<float> SubsurfaceScaleVar =
    cvar::Var("render.subsurface.scale", DefaultSubsurfaceScale)
        .Help("Scale of screen space subsurface scattering; 0 turns it off (UE r.SSS.Scale).")
        .Range(MinSubsurfaceScale, MaxSubsurfaceScale);

constinit CVar<float> PreExposureOverrideVar =
    cvar::Var("render.eye_adaptation.pre_exposure_override", 0.0f)
        .Help("Fixed pre-exposure of automatic pre-exposure views; 0 lets the renderer pick it "
              "from the last exposure (UE r.EyeAdaptation.PreExposureOverride).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<int32> ApplyLocalExposureToBloomVar =
    cvar::Var("render.bloom.apply_local_exposure", 1)
        .Help("Apply the bilateral local exposure to the bloom setup as well (1) or bloom the "
              "scene color without it (0) (UE r.Bloom.ApplyLocalExposure).")
        .Range(0, 1);

constinit CVar<int32> PostProcessingResolutionVar =
    cvar::Var("render.post_processing.quarter_resolution_downsample", 0)
        .Help(
            "Resolution of the scene color that feeds exposure, local exposure and bloom: 0 half, "
            "1 quarter, 2 eighth (UE r.PostProcessing.QuarterResolutionDownsample).")
        .Range(0, static_cast<int32>(LastPostProcessingResolution));

constinit CVar<int32> PostDownsampleQualityVar =
    cvar::Var("render.post_processing.downsample_quality", 0)
        .Help("Quality of the half, quarter and eighth resolution scene color downsamples: 0 one "
              "bilinear sample, 1 four bilinear samples (UE r.PostProcessing.DownsampleQuality).")
        .Range(0, 1);

constinit CVar<int32> PostDownsampleChainQualityVar =
    cvar::Var("render.post_processing.downsample_chain_quality", 1)
        .Help(
            "Quality of the scene and bloom downsample chain stages: 0 one bilinear sample, 1 four "
            "bilinear samples (UE r.PostProcessing.DownsampleChainQuality).")
        .Range(0, 1);

constinit CVar<float> ExposureFusionTargetLuminanceVar =
    cvar::Var("render.local_exposure.fusion_target_luminance", DefaultExposureFusionTargetLuminance)
        .Help("Target tone mapped luminance that weighs the exposures of exposure fusion local "
              "exposure (UE r.LocalExposure.ExposureFusion.TargetLuminance).")
        .Range(NumericLimits<float>::Lowest(), NumericLimits<float>::Max());

constinit CVar<int32> ExposureFusionLevelsVar =
    cvar::Var("render.local_exposure.fusion_levels", DefaultExposureFusionLevels)
        .Help("Number of Laplacian pyramid levels of exposure fusion local exposure; clamped to 1 "
              "through the levels the scene color size allows (UE "
              "r.LocalExposure.ExposureFusion.NumLevels).")
        .Range(NumericLimits<int32>::Min(), NumericLimits<int32>::Max());

constinit CVar<int32> EyeAdaptationVisualizeDebugTypeVar =
    cvar::Var("render.eye_adaptation.visualize_debug_type", 0)
        .Help("HDR visualization mode when the view visualizes HDR: 0 the tone mapped image, 1 the "
              "histogram percentile with the clipped low and high parts in red and blue, 2 the "
              "luminance times render.eye_adaptation.visualize_luminance_scale; other values draw "
              "black (UE r.EyeAdaptation.VisualizeDebugType).")
        .Range(NumericLimits<int32>::Min(), NumericLimits<int32>::Max());

constinit CVar<float> EyeAdaptationVisualizeLuminanceScaleVar =
    cvar::Var("render.eye_adaptation.visualize_luminance_scale", 1.0f)
        .Help("Scale of the luminance the HDR visualization draws in debug type 2 (UE "
              "r.EyeAdaptation.VisualizeLuminanceScale).")
        .Range(NumericLimits<float>::Lowest(), NumericLimits<float>::Max());

constinit CVar<int32> EyeAdaptationMethodOverrideVar =
    cvar::Var("render.eye_adaptation.method_override", ExposureNoMethodOverride)
        .Help("Override the auto exposure method of every view: 1 histogram, 2 basic, 3 manual; "
              "-1 and -2 keep the view setting (UE r.EyeAdaptation.MethodOverride).")
        .Range(ExposureMinMethodOverride, ExposureMaxMethodOverride);

constinit CVar<int32> EyeAdaptationQualityVar =
    cvar::Var("render.eye_adaptation_quality", ExposureDefaultQuality)
        .Help("Eye adaptation quality: 0 turns auto exposure off (manual exposure with a white "
              "point of 1), 1 uses the basic method for automatic views, 2 and 3 keep the view "
              "method (UE r.EyeAdaptationQuality).")
        .Range(0, ExposureMaxQuality);

constinit CVar<float> EyeAdaptationLensAttenuationVar =
    cvar::Var("render.eye_adaptation.lens_attenuation", static_cast<float>(ExposureLensAttenuation))
        .Help("Camera lens attenuation q: 0.78 makes 1 cd/m2 exposure 1 at EV100 0, 0.65 matches "
              "older versions (UE r.EyeAdaptation.LensAttenuation).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<float> EyeAdaptationBlackHistogramBucketInfluenceVar =
    cvar::Var("render.eye_adaptation.black_histogram_bucket_influence",
              static_cast<float>(ExposureBlackBucketInfluence))
        .Help("Weight of fully dark pixels in the exposure histogram: 1 counts them normally, 0 "
              "ignores them (UE r.EyeAdaptation.BlackHistogramBucketInfluence).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<float> EyeAdaptationExponentialTransitionDistanceVar =
    cvar::Var("render.eye_adaptation.exponential_transition_distance",
              static_cast<float>(ExposureExponentialTransitionDistance))
        .Help("F-stops from the target exposure at which the linear adaptation switches to the "
              "slower exponential curve (UE r.EyeAdaptation.ExponentialTransitionDistance; values "
              "below 0.001 would make the curve infinite and are rejected).")
        .Range(static_cast<float>(ExposureMinTransitionDistance), NumericLimits<float>::Max());

constinit CVar<int32> AutoExposureExtendLuminanceRangeVar =
    cvar::Var("render.auto_exposure.extend_default_luminance_range", 1)
        .Help("Auto exposure brightness and histogram settings are EV100 (1) or luminance and "
              "log2 luminance with a white point of 1 (0); with 0 the host must give post settings "
              "in luminance units, the defaults stay EV100 (UE "
              "r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange, which also changes the "
              "post process defaults and does not change at run time).")
        .Range(0, 1);

constinit CVar<int32> AutoExposureLuminanceMethodVar =
    cvar::Var("render.auto_exposure.luminance_method", ExposureLuminanceMethodUniform)
        .Help("Luminance weights of auto exposure: 0 uniform RGB, 1 NTSC (0.3, 0.59, 0.11), 2 "
              "working color space (Rec.709) (UE r.AutoExposure.LuminanceMethod).")
        .Range(ExposureLuminanceMethodUniform, ExposureLuminanceMethodWorkingColorSpace);

constinit CVar<int32> AutoExposureIgnoreMaterialsVar =
    cvar::Var("render.auto_exposure.ignore_materials", 0)
        .Help("Meter histogram auto exposure as if every surface were a perfectly diffuse white "
              "material (UE r.AutoExposure.IgnoreMaterials).")
        .Range(0, 1);

constinit CVar<int32> AutoExposureIgnoreMaterialsReconstructVar =
    cvar::Var("render.auto_exposure.ignore_materials.reconstruct_from_scene_color", 1)
        .Help("Recover the illuminance from the scene color and the surface albedo (1), or sample "
              "the translucency lighting volume (0) (UE "
              "r.AutoExposure.IgnoreMaterials.ReconstructFromSceneColor).")
        .Range(0, 1);

constinit CVar<float> AutoExposureIgnoreMaterialsPositionBiasVar =
    cvar::Var("render.auto_exposure.ignore_materials.evaluation_position_bias",
              DefaultExposureIlluminancePositionBias)
        .Help("Distance in centimeters along the normal at which the translucency lighting volume "
              "is sampled (UE r.AutoExposure.IgnoreMaterials.EvaluationPositionBias).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<float> AutoExposureIgnoreMaterialsLuminanceScaleVar =
    cvar::Var("render.auto_exposure.ignore_materials.luminance_scale",
              DefaultExposureIlluminanceLuminanceScale)
        .Help("Scale from illuminance to the metered luminance (UE "
              "r.AutoExposure.IgnoreMaterials.LuminanceScale).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<float> AutoExposureIgnoreMaterialsMinBaseColorLuminanceVar =
    cvar::Var("render.auto_exposure.ignore_materials.min_base_color_luminance",
              DefaultExposureIlluminanceMinBaseColorLuminance)
        .Help("Diffuse albedo luminance below which the illuminance comes from the translucency "
              "lighting volume (UE r.AutoExposure.IgnoreMaterials.MinBaseColorLuminance).")
        .Range(0.0f, NumericLimits<float>::Max());

constinit CVar<int32> AutoExposureIgnoreMaterialsPrecalculatedVar =
    cvar::Var("render.auto_exposure.ignore_materials.use_precalculated_illuminance", 1)
        .Help("Render the illuminance to a texture (1), or meter the full resolution scene color "
              "(0) (UE r.AutoExposure.IgnoreMaterials.UsePrecalculatedIlluminance).")
        .Range(0, 1);

constinit CVar<int32> AutoExposureIgnoreMaterialsDownscaleFactorVar =
    cvar::Var("render.auto_exposure.ignore_materials.downscale_factor",
              DefaultExposureIlluminanceDownscaleFactor)
        .Help("Downscale factor of the illuminance texture (UE "
              "r.AutoExposure.IgnoreMaterials.DownscaleFactor).")
        .Range(MinExposureIlluminanceDownscaleFactor, MaxExposureIlluminanceDownscaleFactor);

constinit CVar<int32> AutoExposureIgnoreMaterialsDebugVar =
    cvar::Var("render.auto_exposure.ignore_materials.debug", 0)
        .Help("Write the luminance counted by the exposure histogram to a texture for GPU captures "
              "(UE r.AutoExposure.IgnoreMaterials.Debug).")
        .Range(0, 1);

constinit CVar<int32> EyeAdaptationCurveLutVar =
    cvar::Var("render.eye_adaptation.exposure_compensation_curve_lut", 1)
        .Help(
            "Bake the exposure compensation curve to a LUT read on the GPU (1), or evaluate it on "
            "the CPU from the previous average scene luminance (0) (UE "
            "r.EyeAdaptation.ExposureCompensationCurveLUT).")
        .Range(0, 1);

constinit CVar<int32> EyeAdaptationCurveLutSamplesVar =
    cvar::Var("render.eye_adaptation.exposure_compensation_curve_lut.num_samples",
              static_cast<int32>(ExposureCurveLutSize))
        .Help("Samples of the exposure compensation curve LUT (UE "
              "r.EyeAdaptation.ExposureCompensationCurveLUT.NumSamples).")
        .Range(1, ExposureCurveLutMaxSamples);

constinit CVar<float> EyeAdaptationCurveLutMinXVar =
    cvar::Var("render.eye_adaptation.exposure_compensation_curve_lut.min_x",
              static_cast<float>(ExposureCurveLutMinEv))
        .Help("Lowest average scene EV100 baked into the exposure compensation curve LUT (UE "
              "r.EyeAdaptation.ExposureCompensationCurveLUT.MinX).")
        .Range(NumericLimits<float>::Lowest(), NumericLimits<float>::Max());

constinit CVar<float> EyeAdaptationCurveLutMaxXVar =
    cvar::Var("render.eye_adaptation.exposure_compensation_curve_lut.max_x",
              static_cast<float>(ExposureCurveLutMaxEv))
        .Help("Highest average scene EV100 baked into the exposure compensation curve LUT; max_x "
              "below min_x bakes a reversed axis and max_x equal to min_x uses the curve value at "
              "min_x (UE "
              "r.EyeAdaptation.ExposureCompensationCurveLUT.MaxX).")
        .Range(NumericLimits<float>::Lowest(), NumericLimits<float>::Max());

constinit CVar<int32> LocalExposureVisualizationModeVar =
    cvar::Var("render.local_exposure.visualization_mode", 0)
        .Help("Local exposure visualization mode when the view visualizes local exposure: 0 "
              "overview, 1 local exposure, 2 thresholds, 3 base luminance, 4 detail luminance, 5 "
              "valid bilateral grid lookup, 6 fusion base exposure, 7 fusion shadows exposure, 8 "
              "fusion highlights exposure, 9 fusion weights; clamped to 0 through 9 (UE "
              "r.LocalExposure.VisualizationMode).")
        .Range(NumericLimits<int32>::Min(), NumericLimits<int32>::Max());

constinit CVar<int32> SubsurfaceHalfResVar =
    cvar::Var("render.subsurface.half_res", 1)
        .Help("Screen space subsurface scattering at half resolution (1) or full resolution (0) "
              "(UE r.SSS.HalfRes).")
        .Range(0, 1);

constinit CVar<float> SubsurfaceSubpixelThresholdVar =
    cvar::Var("render.subsurface.subpixel_threshold", DefaultSubsurfaceSubpixelThreshold)
        .Help("Center sample CDF at or above which a subsurface pixel scatters only inside itself "
              "and its tile passes through without scattering (UE r.SSS.Subpixel.Threshold).")
        .Range(MinSubsurfaceSubpixelThreshold, MaxSubsurfaceSubpixelThreshold);

constinit CVar<int32> SubsurfaceSampleSetVar =
    cvar::Var("render.subsurface.sample_set", static_cast<int32>(DefaultSubsurfaceSampleSet))
        .Help("Separable subsurface scattering kernel: 0 uses 6 samples per side, 1 uses 9, 2 "
              "uses 13 (UE r.SSS.SampleSet).")
        .Range(0, static_cast<int32>(MaxSubsurfaceSampleSet));

constinit CVar<int32> SubsurfaceFilterVar =
    cvar::Var("render.subsurface.filter", 1)
        .Help("Separable subsurface scattering input filter: 1 bilinear, 0 point (UE "
              "r.SSS.Filter).")
        .Range(0, 1);

constinit CVar<int32> SubsurfaceHalfResForceSeparableVar =
    cvar::Var("render.subsurface.half_res.force_separable", 1)
        .Help("Half resolution subsurface scattering always uses the separable filter (1) or "
              "follows each profile's implementation (0) (UE r.SSS.HalfRes.ForceSeparable).")
        .Range(0, 1);

constinit CVar<int32> SubsurfaceBurleyQualityVar =
    cvar::Var("render.subsurface.burley.quality", 1)
        .Help("Burley subsurface scattering quality: 0 always falls back to the separable filter, "
              "1 runs Burley importance sampling unless half resolution forces separable (UE "
              "r.SSS.Burley.Quality).")
        .Range(0, 1);

constinit CVar<int32> SubsurfaceBurleyNumSamplesOverrideVar =
    cvar::Var("render.subsurface.burley.num_samples_override", 0)
        .Help("Fixed Burley sample count per pixel; 0 chooses it from the quality history (UE "
              "r.SSS.Burley.NumSamplesOverride).")
        .Range(0, static_cast<int32>(MaxSubsurfaceBurleyNumSamplesOverride));

constinit CVar<int32> SubsurfaceBurleyMinMipsTileCountVar =
    cvar::Var("render.subsurface.burley.min_generate_mips_tile_count",
              static_cast<int32>(DefaultSubsurfaceBurleyMinMipsTileCount))
        .Help("Minimum number of Burley tiles at which Burley samples read the radiance mips; 0 "
              "always reads them (UE r.SSS.Burley.MinGenerateMipsTileCount).")
        .Range(0, NumericLimits<int32>::Max());

constinit CVar<int32> SubsurfaceBurleyProfileIdCacheVar =
    cvar::Var("render.subsurface.burley.profile_id_cache", 1)
        .Help("Burley samples read subsurface profile ids from a per-pixel cache written by the "
              "setup pass (1) or from the GBuffer (0) (UE r.SSS.Burley.EnableProfileIdCache).")
        .Range(0, 1);

constinit CVar<int32> SubsurfaceBurleyBilateralFilterVar =
    cvar::Var("render.subsurface.burley.bilateral_filter", 1)
        .Help("Burley bilateral weight: 1 uses depth and normal, 0 uses depth only (UE "
              "r.SSS.Burley.BilateralFilterKernelFunctionType).")
        .Range(0, 1);

constinit CVar<int32> TranslucencyStandardSeparatedVar =
    cvar::Var("render.translucency.standard_separated", 0)
        .Help("Render translucency into a separate buffer when a single-sample view has "
              "refraction, so refraction bends only the scene color and translucent surfaces do "
              "not refract themselves: 1 on, 0 off (UE r.Translucency.StandardSeparated, which "
              "defaults to 0).")
        .Range(0, 1);

constinit CVar<int32> TranslucencySeparateVar =
    cvar::Var("render.translucency.separate", 1)
        .Help("Render After DOF and After Motion Blur translucency into separate buffers that are "
              "composited after refraction (After DOF) and after temporal AA (After Motion "
              "Blur): 1 on, 0 off draws all translucency into the scene color in one sorted "
              "pass (UE r.SeparateTranslucency, which defaults to 1).")
        .Range(0, 1);

constinit CVar<float> TranslucencyAutoBeforeDepthOfFieldVar =
    cvar::Var("render.translucency.auto_before_depth_of_field", 0.5f)
        .Help("Draw After DOF translucency before depth of field when it is farther than focal "
              "distance / (1 - value), so it blurs with the background: negative turns this off "
              "(UE r.Translucency.AutoBeforeDOF, which defaults to 0.5).");

constinit CVar<int32> SubsurfaceSamplingChannelVar =
    cvar::Var("render.subsurface.profile.sampling_channel",
              static_cast<int32>(SubsurfaceSamplingChannel::MaxMeanFreePath))
        .Help("Channel stored in the alpha of the subsurface profile atlas albedo and diffuse mean "
              "free path texels: the largest diffuse mean free path (0) or the largest mean free "
              "path (1) (UE r.SSProfilesSamplingChannelSelection). Changing it rebuilds the atlas.")
        .Range(static_cast<int32>(SubsurfaceSamplingChannel::MaxDiffuseMeanFreePath),
               static_cast<int32>(SubsurfaceSamplingChannel::MaxMeanFreePath));

constinit CVar<int32> MaxAnisotropyVar =
    cvar::Var("render.max_anisotropy", static_cast<int32>(graphics::DefaultDeviceMaxAnisotropy))
        .Help("Maximum anisotropy for samplers that use the global value (0 in the cooked "
              "sampler and the material shared samplers). The device limit can lower it (UE "
              "r.MaxAnisotropy).")
        .Range(static_cast<int32>(graphics::MinMaxAnisotropy),
               static_cast<int32>(graphics::MaxMaxAnisotropy));

constinit CVar<int32> SparseVolumeTextureVar =
    cvar::Var("render.sparse_volume_texture", 1)
        .Help("Creates the GPU tile pools and page tables of sparse volume textures; 0 keeps the "
              "textures without GPU resources so they have no binding (UE r.SparseVolumeTexture).")
        .Range(0, 1);

// sparse volume texture 스트리밍(48.9절 9 — UE r.SparseVolumeTexture.Streaming.*)이다.
constinit CVar<int32> SvtStreamingForceBlockingRequestsVar =
    cvar::Var("render.sparse_volume_texture.streaming.force_blocking_requests", 0)
        .Help("Makes every sparse volume texture streaming request blocking: the renderer waits "
              "for the reads in the same update (UE "
              "r.SparseVolumeTexture.Streaming.ForceBlockingRequests).")
        .Range(0, 1);

constinit CVar<int32> SvtStreamingEmptyPhysicalTileTexturesVar =
    cvar::Var("render.sparse_volume_texture.streaming.empty_physical_tile_textures", 0)
        .Help("Debug: when it changes from 0 to 1, the next streaming update evicts every "
              "streamed sparse volume texture tile and cancels the pending reads; set it back to "
              "0 to repeat (UE r.SparseVolumeTexture.Streaming.EmptyPhysicalTileTextures).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> SvtStreamingMaxPendingRequestsVar =
    cvar::Boot("render.sparse_volume_texture.streaming.max_pending_requests", 8192)
        .Help("Maximum number of sparse volume texture streaming reads in flight (UE "
              "r.SparseVolumeTexture.Streaming.MaxPendingRequests).")
        .Range(1, 1 << 20);

constinit CVar<int32> SvtStreamingRequestSizeVar =
    cvar::Var("render.sparse_volume_texture.streaming.request_size", -1)
        .Help("Target size in KiB of one sparse volume texture streaming read; contiguous tiles "
              "are split at this size, -1 or 0 does not split (UE "
              "r.SparseVolumeTexture.Streaming.RequestSize).")
        .Range(-1, 1 << 20);

constinit CVar<int32> SvtStreamingBandwidthLimitVar =
    cvar::Var("render.sparse_volume_texture.streaming.bandwidth_limit", 512)
        .Help("Sparse volume texture streaming bandwidth limit in MiB/s; instances lower their "
              "mip until the sum fits, 0 disables the limit (UE "
              "r.SparseVolumeTexture.Streaming.BandwidthLimit).")
        .Range(0, 1 << 20);

constinit CVar<int32> SvtStreamingInstanceCleanupThresholdVar =
    cvar::Var("render.sparse_volume_texture.streaming.instance_cleanup_threshold", 5)
        .Help("Streaming updates without a request after which a sparse volume texture playback "
              "instance is removed (UE r.SparseVolumeTexture.Streaming.InstanceCleanupThreshold).")
        .Range(1, 1 << 20);

constinit CVar<float> SvtStreamingInstanceWindowSizeVar =
    cvar::Var("render.sparse_volume_texture.streaming.instance_window_size", 5.0f)
        .Help("Frame distance within which requests with the same key join one sparse volume "
              "texture playback instance (UE r.SparseVolumeTexture.Streaming.InstanceWindowSize).")
        .Range(0.0f, 1000000.0f);

constinit CVar<int32> SvtStreamingForceEstimateFrameRateVar =
    cvar::Var("render.sparse_volume_texture.streaming.force_estimate_frame_rate", 0)
        .Help("Estimates the playback frame rate from the request frames and times even when the "
              "request carries one (UE r.SparseVolumeTexture.Streaming.ForceEstimateFrameRate).")
        .Range(0, 1);

constinit CVar<int32> SvtStreamingRequestSizeGranularityVar =
    cvar::Var("render.sparse_volume_texture.streaming.request_size_granularity", 128 * 1024)
        .Help("Byte granularity the streaming bandwidth and prefetch sizes are rounded up to (UE "
              "r.SparseVolumeTexture.Streaming.RequestSizeGranularity).")
        .Range(1, 1 << 30);

namespace texture_streaming = texture_streaming_cvars_detail;

// 텍스처 품질 묶음이다(UE BaseScalability.ini [TextureQuality@0..Cine]의 r.MaxAnisotropy와
// r.Streaming.PoolSize·LimitPoolSizeToVRAM·Boost·MaxNumTexturesToStreamPerFrame). UE의
// r.Streaming.MipBias는 예산이 모자랄 때 깎아도 되는 mip의 수다. Rocks의 상주 계획은 그런 한도 없이
// 예산에 맞추므로 등급이 정하지 않는다.
constinit cvar::CVarGroup TextureQualityGroup =
    cvar::Group("quality.texture", DefaultTextureQualityLevel)
        .Help("Texture scalability (UE TextureQuality)")
        .Level(0, {{MaxAnisotropyVar, 1},
                   {texture_streaming::PoolSizeVar, 400},
                   {texture_streaming::LimitToVramVar, true},
                   {texture_streaming::BoostVar, 0.3f},
                   {texture_streaming::MaxUploadsVar, 1}})
        .Level(1, {{MaxAnisotropyVar, 2},
                   {texture_streaming::PoolSizeVar, 600},
                   {texture_streaming::LimitToVramVar, true},
                   {texture_streaming::BoostVar, 1.0f},
                   {texture_streaming::MaxUploadsVar, 0}})
        .Level(2, {{MaxAnisotropyVar, 4},
                   {texture_streaming::PoolSizeVar, 800},
                   {texture_streaming::LimitToVramVar, true},
                   {texture_streaming::BoostVar, 1.0f},
                   {texture_streaming::MaxUploadsVar, 0}})
        .Level(3, {{MaxAnisotropyVar, 8},
                   {texture_streaming::PoolSizeVar, 1000},
                   {texture_streaming::LimitToVramVar, false},
                   {texture_streaming::BoostVar, 1.0f},
                   {texture_streaming::MaxUploadsVar, 0}})
        .Level(4, {{MaxAnisotropyVar, 8},
                   {texture_streaming::PoolSizeVar, 3000},
                   {texture_streaming::LimitToVramVar, false},
                   {texture_streaming::BoostVar, 1.0f},
                   {texture_streaming::MaxUploadsVar, 0}});

constinit cvar::BootCVar<int32> LightGridPixelSizeVar =
    cvar::Boot("render.light_grid.pixel_size", static_cast<int32>(LightGridDefaultPixelSize))
        .Help("Forward+ light grid cell size in pixels.")
        .Range(8, 256);

constinit cvar::BootCVar<int32> LightGridSizeZVar =
    cvar::Boot("render.light_grid.size_z", static_cast<int32>(LightGridDefaultSizeZ))
        .Help("Forward+ light grid depth slices.")
        .Range(2, 256);

constinit cvar::BootCVar<int32> LightGridMaxLightsPerCellVar =
    cvar::Boot("render.light_grid.max_lights_per_cell",
               static_cast<int32>(LightGridDefaultMaxLightsPerCell))
        .Help("Average light list entries per light grid cell; the list holds cells times this "
              "value (the device typed buffer limit can lower it). Overflowing cells shade every "
              "visible local light.")
        .Range(1, 1024);

constinit cvar::BootCVar<float> LightCullingMaxDistanceVar =
    cvar::Boot("render.light_culling_max_distance",
               static_cast<float>(LightCullingDefaultMaxDistance))
        .Help("Farthest distance in cm the light grid covers.")
        .Range(1000.0f, 100000000.0f);

// contact shadow(Renderer 34.2절 RS10e1 — UE r.ContactShadows 기본 1)다.
constinit CVar<int32> ContactShadowsVar =
    cvar::Var("render.contact_shadows", 1)
        .Help("Screen space contact shadows of lights with a contact shadow length (UE "
              "r.ContactShadows). 0 turns them off; eye surfaces still trace their implicit "
              "length.")
        .Range(0, 1);

// 볼륨 안개(Renderer 40.5a절 VF1 — UE r.VolumetricFog.* 기본값, VolumetricFog.cpp:94–197)다.
constinit CVar<int32> VolumetricFogVar =
    cvar::Var("render.volumetric_fog", 1)
        .Help("Volumetric fog of height fogs that enable it (UE r.VolumetricFog).")
        .Range(0, 1);

constinit CVar<int32> VolumetricFogGridPixelSizeVar =
    cvar::Var("render.volumetric_fog.grid_pixel_size",
              static_cast<int32>(VolumetricFogDefaultGridPixelSize))
        .Help("Volumetric fog froxel size in pixels (UE r.VolumetricFog.GridPixelSize).")
        .Range(1, 256);

constinit CVar<int32> VolumetricFogGridSizeZVar =
    cvar::Var("render.volumetric_fog.grid_size_z",
              static_cast<int32>(VolumetricFogDefaultGridSizeZ))
        .Help("Volumetric fog froxel slice count (UE r.VolumetricFog.GridSizeZ).")
        .Range(1, static_cast<int32>(VolumetricFogMaxGridSizeZ));

constinit CVar<float> VolumetricFogDepthDistributionScaleVar =
    cvar::Var("render.volumetric_fog.depth_distribution_scale",
              VolumetricFogDefaultDepthDistributionScale)
        .Help(
            "Volumetric fog slice distribution scale (UE r.VolumetricFog.DepthDistributionScale).")
        .Range(0.01f, 1000.0f);

constinit CVar<int32> VolumetricFogTemporalReprojectionVar =
    cvar::Var("render.volumetric_fog.temporal_reprojection", 1)
        .Help("Blend volumetric fog with the reprojected previous frame (UE "
              "r.VolumetricFog.TemporalReprojection).")
        .Range(0, 1);

constinit CVar<int32> VolumetricFogJitterVar =
    cvar::Var("render.volumetric_fog.jitter", 1)
        .Help("Jitter volumetric fog samples every frame (UE r.VolumetricFog.Jitter).")
        .Range(0, 1);

constinit CVar<float> VolumetricFogHistoryWeightVar =
    cvar::Var("render.volumetric_fog.history_weight", VolumetricFogDefaultHistoryWeight)
        .Help("Weight of the reprojected history (UE r.VolumetricFog.HistoryWeight).")
        .Range(0.0f, 0.999f);

constinit CVar<int32> VolumetricFogHistoryMissSupersampleCountVar =
    cvar::Var("render.volumetric_fog.history_miss_supersample_count",
              static_cast<int32>(VolumetricFogDefaultHistoryMissSupersampleCount))
        .Help("Samples of a froxel without history, snapped to 1, 4, 8 or 16 (UE "
              "r.VolumetricFog.HistoryMissSupersampleCount).")
        .Range(1, 16);

constinit CVar<float> VolumetricFogInverseSquaredLightDistanceBiasScaleVar =
    cvar::Var("render.volumetric_fog.inverse_squared_light_distance_bias_scale", 1.0f)
        .Help("Scale of the froxel size bias of local light falloff (UE "
              "r.VolumetricFog.InverseSquaredLightDistanceBiasScale).")
        .Range(0.0f, 100.0f);

constinit CVar<int32> VolumetricFogEmissiveVar =
    cvar::Var("render.volumetric_fog.emissive", 1)
        .Help("Emissive volumetric fog media (UE r.VolumetricFog.Emissive).")
        .Range(0, 1);

constinit CVar<int32> VolumetricFogConservativeDepthVar =
    cvar::Var("render.volumetric_fog.conservative_depth", 1)
        .Help("Skip froxels behind opaque surfaces (UE r.VolumetricFog.ConservativeDepth).")
        .Range(0, 1);

// 깊이 제약·적분 결과 필터(Renderer 43.5g절 BW6a — UE
// r.VolumetricFog.GridCenterOffsetFromDepthBuffer·OffsetThresholdToAcceptDepthBufferOffset·
// Filtering.Quality 기본값)다.
constinit CVar<float> VolumetricFogGridCenterOffsetFromDepthVar =
    cvar::Var("render.volumetric_fog.grid_center_offset_from_depth",
              VolumetricFogGridCenterOffsetFromDepth)
        .Help("Slices to move froxel samples in front of the depth buffer to reduce light leaking "
              "through walls; negative disables (UE "
              "r.VolumetricFog.GridCenterOffsetFromDepthBuffer).")
        .Range(-1.0f, 16.0f);

constinit CVar<float> VolumetricFogOffsetThresholdToAcceptDepthOffsetVar =
    cvar::Var("render.volumetric_fog.offset_threshold_to_accept_depth_offset",
              VolumetricFogDepthOffsetThreshold)
        .Help("Largest slice distance a sample is moved forward to the depth buffer; 1 only moves "
              "the first layer (UE r.VolumetricFog.OffsetThresholdToAcceptDepthBufferOffset).")
        .Range(0.0f, 16.0f);

constinit CVar<int32> VolumetricFogFilteringQualityVar =
    cvar::Var("render.volumetric_fog.filtering_quality", 0)
        .Help("Height fog pass filtering of the integrated volume: 0 trilinear, 1 bicubic, 2 "
              "tricubic (UE r.VolumetricFog.Filtering.Quality).")
        .Range(0, static_cast<int32>(VolumetricFogMaxFilteringQuality));

// 지역 안개 볼륨(Renderer 40.5e절 LFV1 — UE r.LocalFogVolume.* 기본값, LocalFogVolumeRendering.cpp:
// 13–168)이다.
constinit CVar<int32> LocalFogVolumeVar = cvar::Var("render.local_fog_volume", 1)
                                              .Help("Local fog volumes (UE r.LocalFogVolume).")
                                              .Range(0, 1);

constinit CVar<float> LocalFogVolumeGlobalStartDistanceVar =
    cvar::Var("render.local_fog_volume.global_start_distance",
              LocalFogVolumeDefaultGlobalStartDistance)
        .Help("Distance in cm from the camera where every local fog volume starts to appear (UE "
              "r.LocalFogVolume.GlobalStartDistance).")
        .Range(LocalFogVolumeMinGlobalStartDistance, 100000000.0f);

constinit CVar<int32> LocalFogVolumeTilePixelSizeVar =
    cvar::Var("render.local_fog_volume.tile_pixel_size",
              static_cast<int32>(LocalFogVolumeDefaultTilePixelSize))
        .Help("Screen tile size in pixels for local fog volume culling (UE "
              "r.LocalFogVolume.TilePixelSize).")
        .Range(static_cast<int32>(LocalFogVolumeMinTilePixelSize),
               static_cast<int32>(LocalFogVolumeMaxTilePixelSize));

constinit CVar<int32> LocalFogVolumeTileMaxInstanceCountVar =
    cvar::Var("render.local_fog_volume.tile_max_instance_count",
              static_cast<int32>(LocalFogVolumeDefaultTileMaxInstanceCount))
        .Help("Most local fog volumes drawn in a view; the farthest and lowest priority ones are "
              "left out (UE r.LocalFogVolume.TileMaxInstanceCount).")
        .Range(1, static_cast<int32>(LocalFogVolumeMaxTileMaxInstanceCount));

// 볼륨 안개 주입(Renderer 40.5f절 LFV2 — UE LocalFogVolumeRendering.cpp:30–40)이다.
constinit CVar<int32> LocalFogVolumeRenderIntoVolumetricFogVar =
    cvar::Var("render.local_fog_volume.render_into_volumetric_fog", 1)
        .Help(
            "Voxelize local fog volumes into the volumetric fog where it is drawn; the analytical "
            "evaluation then skips the volumetric fog range (UE "
            "r.LocalFogVolume.RenderIntoVolumetricFog).")
        .Range(0, 1);

constinit CVar<float> LocalFogVolumeMaxDensityIntoVolumetricFogVar =
    cvar::Var("render.local_fog_volume.max_density_into_volumetric_fog",
              LocalFogVolumeDefaultMaxDensityIntoVolumetricFog)
        .Help("Largest extinction (1/cm) a local fog volume adds to a volumetric fog froxel (UE "
              "r.LocalFogVolume.MaxDensityIntoVolumetricFog).")
        .Range(0.0f, 100000000.0f);

// 광선 축(Renderer 40.5g절 LS1 — UE r.LightShaft* 기본값, LightShaftRendering.cpp:18–75)이다.
constinit CVar<int32> LightShaftQualityVar =
    cvar::Var("render.light_shaft.quality", 1)
        .Help("Light shaft occlusion and bloom of directional lights (UE r.LightShaftQuality).")
        .Range(0, 1);

constinit CVar<int32> LightShaftAllowTaaVar =
    cvar::Var("render.light_shaft.allow_taa", 1)
        .Help("Temporal filtering of light shafts in temporal anti-aliasing views (UE "
              "r.LightShaftAllowTAA).")
        .Range(0, 1);

constinit CVar<int32> LightShaftDownsampleFactorVar =
    cvar::Var("render.light_shaft.downsample_factor",
              static_cast<int32>(LightShaftDefaultDownsampleFactor))
        .Help("Downsample factor of the light shaft textures (UE r.LightShaftDownSampleFactor).")
        .Range(static_cast<int32>(LightShaftMinDownsampleFactor),
               static_cast<int32>(LightShaftMaxDownsampleFactor));

constinit CVar<int32> LightShaftBlurPassesVar =
    cvar::Var("render.light_shaft.blur_passes", static_cast<int32>(LightShaftDefaultBlurPasses))
        .Help("Number of light shaft radial blur passes (UE r.LightShaftBlurPasses).")
        .Range(0, static_cast<int32>(LightShaftMaxBlurPasses));

constinit CVar<float> LightShaftFirstPassDistanceVar =
    cvar::Var("render.light_shaft.first_pass_distance", LightShaftDefaultFirstPassDistance)
        .Help("Fraction of the distance to the light blurred by the first radial blur pass (UE "
              "r.LightShaftFirstPassDistance).")
        .Range(0.0f, 1.0f);

// 반투명 조명 볼륨(Renderer 52.5절 TLV1 — UE r.TranslucencyLightingVolume.* 기본값,
// TranslucentLighting.cpp:76–268)이다.
constinit CVar<int32> TranslucencyLightingVolumeVar =
    cvar::Var("render.translucency_lighting_volume", 1)
        .Help("Deferred views build the translucency lighting volume (UE "
              "r.TranslucencyLightingVolume).")
        .Range(0, 1);

constinit CVar<int32> TranslucencyLightingVolumeDimVar =
    cvar::Var("render.translucency_lighting_volume.dim", TranslucencyLightingVolumeDefaultDim)
        .Help("Dimension of the translucency lighting volume textures (UE "
              "r.TranslucencyLightingVolume.Dim).")
        .Range(TranslucencyLightingVolumeMinDim, TranslucencyLightingVolumeMaxDim);

constinit CVar<float> TranslucencyLightingVolumeInnerDistanceVar =
    cvar::Var("render.translucency_lighting_volume.inner_distance",
              TranslucencyLightingVolumeDefaultInnerDistance)
        .Help("Distance from the camera where the first volume cascade ends (UE "
              "r.TranslucencyLightingVolume.InnerDistance).")
        .Range(0.0f, TranslucencyLightingVolumeMaxDistance);

constinit CVar<float> TranslucencyLightingVolumeOuterDistanceVar =
    cvar::Var("render.translucency_lighting_volume.outer_distance",
              TranslucencyLightingVolumeDefaultOuterDistance)
        .Help("Distance from the camera where the second volume cascade ends (UE "
              "r.TranslucencyLightingVolume.OuterDistance).")
        .Range(0.0f, TranslucencyLightingVolumeMaxDistance);

constinit CVar<float> TranslucencyLightingVolumeMinFovVar =
    cvar::Var("render.translucency_lighting_volume.min_fov",
              TranslucencyLightingVolumeDefaultMinFov)
        .Help("Smallest field of view in degrees used to fit the volume when it adapts to the "
              "perspective (UE r.TranslucencyLightingVolume.MinFOV).")
        .Range(0.0f, TranslucencyLightingVolumeMaxFov);

constinit CVar<float> TranslucencyLightingVolumeFovSnapFactorVar =
    cvar::Var("render.translucency_lighting_volume.fov_snap_factor",
              TranslucencyLightingVolumeDefaultFovSnapFactor)
        .Help("Field of view snap step in degrees used to fit the volume (UE "
              "r.TranslucencyLightingVolume.FOVSnapFactor).")
        .Range(0.0f, TranslucencyLightingVolumeMaxFov);

constinit CVar<int32> TranslucencyLightingVolumeAdaptToPerspectiveVar =
    cvar::Var("render.translucency_lighting_volume.adapt_to_perspective", 0)
        .Help("The volume adapts to the perspective field of view (UE "
              "r.TranslucencyLightingVolume.AdaptToPerspective).")
        .Range(0, 1);

constinit CVar<int32> TranslucencyLightingVolumeFreezePositionVar =
    cvar::Var("render.translucency_lighting_volume.debug.freeze_position", 0)
        .Help("The volume keeps the bounds of the last update (UE "
              "r.TranslucencyLightingVolume.Debug.FreezePosition).")
        .Range(0, 1);

constinit CVar<float> TranslucencyLightingVolumePositionOffsetRadiusVar =
    cvar::Var("render.translucency_lighting_volume.position_offset_radius", 0.0f)
        .Help("Radius of the per-pixel position offset when sampling the volume (UE "
              "r.TranslucencyLightingVolume.PositionOffsetRadius).")
        .Range(0.0f, TranslucencyLightingVolumeMaxDistance);

// 광원 주입(Renderer 52.6절 TLV2 — UE TranslucentLighting.cpp:172–190)이다.
constinit CVar<int32> TranslucencyLightingVolumeBatchVar =
    cvar::Var("render.translucency_lighting_volume.batch", 1)
        .Help("Batches the supported local lights into one injection dispatch per cascade (UE "
              "r.TranslucencyLightingVolume.Batch).")
        .Range(0, 1);

constinit CVar<int32> TranslucencyLightingVolumeAccurateRectLightsVar =
    cvar::Var("render.translucency_lighting_volume.accurate_rect_lights", 1)
        .Help("Rect lights integrate their area in the volume; off approximates them as spot "
              "lights (UE r.TranslucencyLightingVolume.AccurateRectLights).")
        .Range(0, 1);

// 그림자 주입(Renderer 52.7절 TLV3a — UE TranslucentLighting.cpp
// r.TranslucencyLightingVolume.InjectDirectionalLightCSM)이다.
constinit CVar<int32> TranslucencyLightingVolumeInjectDirectionalLightCsmVar =
    cvar::Var("render.translucency_lighting_volume.inject_directional_light_csm", 1)
        .Help("Directional light cascade entries sample the cascaded shadow maps; off keeps only "
              "the cascade clip and masking (UE "
              "r.TranslucencyLightingVolume.InjectDirectionalLightCSM).")
        .Range(0, 1);

// 공간 blur(Renderer 52.9절 TLV4a — UE TranslucentLighting.cpp:101–108)다.
constinit CVar<int32> TranslucencyLightingVolumeBlurVar =
    cvar::Var("render.translucency_lighting_volume.blur", 1)
        .Help("Blurs the translucency lighting volumes after injection (UE "
              "r.TranslucencyLightingVolume.Blur).")
        .Range(0, 1);

// temporal 누적(Renderer 52.10절 TLV5a — UE TranslucentLighting.cpp:139–151)이다.
constinit CVar<int32> TranslucencyLightingVolumeTemporalVar =
    cvar::Var("render.translucency_lighting_volume.temporal", 0)
        .Help("Accumulates the translucency lighting volumes over frames with a reprojected "
              "history (UE r.TranslucencyLightingVolume.Temporal).")
        .Range(0, 1);

constinit CVar<float> TranslucencyLightingVolumeHistoryWeightVar =
    cvar::Var("render.translucency_lighting_volume.temporal.history_weight",
              TranslucencyLightingVolumeDefaultHistoryWeight)
        .Help("Weight of the history in the temporal accumulation (UE "
              "r.TranslucencyLightingVolume.Temporal.HistoryWeight).")
        .Range(0.0f, 1.0f);

// voxel 표지(Renderer 52.11절 TLV5b2 — UE TranslucentLighting.cpp
// r.TranslucencyLightingVolume.MarkVoxels)다.
constinit CVar<int32> TranslucencyLightingVolumeMarkVoxelsVar =
    cvar::Var("render.translucency_lighting_volume.mark_voxels", 0)
        .Help("Translucent surfaces mark the volume voxels they cover so that only marked voxels "
              "receive the batched light injection (UE r.TranslucencyLightingVolume.MarkVoxels).")
        .Range(0, 1);

// voxel 구 시각화(Renderer 52.12절 TLV7a — UE TranslucentLighting.cpp
// r.TranslucencyLightingVolume.Visualize·Visualize.RadiusScale·VisualizeCascadeIndex)다.
constinit CVar<int32> TranslucencyLightingVolumeVisualizeVar =
    cvar::Var("render.translucency_lighting_volume.visualize", 0)
        .Help("Draws a sphere lit by the volume at every voxel (UE "
              "r.TranslucencyLightingVolume.Visualize).")
        .Range(0, 1);
constinit CVar<float> TranslucencyLightingVolumeVisualizeRadiusScaleVar =
    cvar::Var("render.translucency_lighting_volume.visualize.radius_scale",
              TranslucencyLightingVolumeDefaultVisualizeRadiusScale)
        .Help("Scales the radius of the visualized voxel spheres in centimeters (UE "
              "r.TranslucencyLightingVolume.Visualize.RadiusScale).")
        .Range(0.0f, TranslucencyLightingVolumeMaxDistance);
constinit CVar<int32> TranslucencyLightingVolumeVisualizeCascadeIndexVar =
    cvar::Var("render.translucency_lighting_volume.visualize_cascade_index",
              TranslucencyLightingVolumeVisualizeAllCascades)
        .Help("Volume cascade to visualize; -1 shows both (UE "
              "r.TranslucencyLightingVolume.VisualizeCascadeIndex).")
        .Range(TranslucencyLightingVolumeVisualizeAllCascades,
               static_cast<int32>(TranslucencyLightingVolumeCascadeCount) - 1);
// debug 출력(Renderer 52.12절 TLV7b2)이다.
constinit CVar<int32> TranslucencyLightingVolumeDebugVar =
    cvar::Var("render.translucency_lighting_volume.debug", 0)
        .Help("Prints the volume boxes, sizes, visible voxel counts and marked voxels of each "
              "cascade (UE r.TranslucencyLightingVolume.Debug).")
        .Range(0, 1);

// 셰이더 print(Renderer 52.12절 TLV7b1 — UE ShaderPrint.cpp r.ShaderPrint.*)다.
constinit CVar<int32> DebugPrintFontSizeVar =
    cvar::Var("render.debug_print.font_size", 8)
        .Help("Glyph size of the shader print output in pixels (UE r.ShaderPrint.FontSize).")
        .Range(1, 64);
constinit CVar<int32> DebugPrintFontSpacingXVar =
    cvar::Var("render.debug_print.font_spacing_x", 0)
        .Help("Horizontal pixels added between shader print glyphs (UE "
              "r.ShaderPrint.FontSpacingX).")
        .Range(0, 64);
constinit CVar<int32> DebugPrintFontSpacingYVar =
    cvar::Var("render.debug_print.font_spacing_y", 8)
        .Help("Vertical pixels added between shader print lines (UE "
              "r.ShaderPrint.FontSpacingY).")
        .Range(0, 64);
constinit CVar<int32> DebugPrintMaxCharactersVar =
    cvar::Var("render.debug_print.max_characters", 2048)
        .Help("Shader print characters available on top of what each feature requests (UE "
              "r.ShaderPrint.MaxCharacters).")
        .Range(0, static_cast<int32>(DebugPrintCharacterLimit));
constinit CVar<int32> DebugPrintMaxLinesVar =
    cvar::Var("render.debug_print.max_lines", 1024)
        .Help("Shader print lines available on top of what each feature requests (UE "
              "r.ShaderPrint.MaxLine).")
        .Range(0, static_cast<int32>(DebugPrintPrimitiveLimit));
constinit CVar<int32> DebugPrintMaxTrianglesVar =
    cvar::Var("render.debug_print.max_triangles", 1024)
        .Help("Shader print triangles available on top of what each feature requests (UE "
              "r.ShaderPrint.MaxTriangle).")
        .Range(0, static_cast<int32>(DebugPrintPrimitiveLimit));
constinit CVar<int32> DebugPrintDrawOccludedLinesVar =
    cvar::Var("render.debug_print.draw_occluded_lines", 1)
        .Help("Draws shader print lines and triangles hidden by the scene darker instead of "
              "dropping them (UE r.ShaderPrint.DrawOccludedLines).")
        .Range(0, 1);

// 볼륨 구름(Renderer 44.5a절 VC1 — UE r.VolumetricCloud.* 기본값, VolumetricCloudRendering.cpp:
// 46–80)이다.
constinit CVar<int32> VolumetricCloudVar =
    cvar::Var("render.volumetric_cloud", 1)
        .Help("Volumetric cloud components are rendered when this is not 0 (UE r.VolumetricCloud).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudDistanceToSampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.distance_to_sample_max_count",
              VolumetricCloudDefaultDistanceToSampleMaxCount)
        .Help("Tracing distance in kilometers at which a cloud ray reaches its largest sample "
              "count (UE r.VolumetricCloud.DistanceToSampleMaxCount).")
        .Range(0.0f, 1000000.0f);

constinit CVar<int32> VolumetricCloudSampleMinCountVar =
    cvar::Var("render.volumetric_cloud.sample_min_count",
              static_cast<int32>(VolumetricCloudDefaultSampleMinCount))
        .Help("Smallest number of samples along a traced cloud ray (UE "
              "r.VolumetricCloud.SampleMinCount).")
        .Range(0, 65536);

constinit CVar<int32> VolumetricCloudSampleClampCountVar =
    cvar::Var("render.volumetric_cloud.sample_clamp_count",
              static_cast<int32>(VolumetricCloudDefaultSampleClampCount))
        .Help("Upper clamp of the evaluated cloud ray sample count (UE "
              "r.VolumetricCloud.SampleClampCount).")
        .Range(0, static_cast<int32>(VolumetricCloudDefaultSampleClampCount));

constinit CVar<float> VolumetricCloudViewRaySampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.view_ray_sample_max_count",
              VolumetricCloudDefaultViewRaySampleMaxCount)
        .Help("Largest number of samples of primary cloud rays in views (UE "
              "r.VolumetricCloud.ViewRaySampleMaxCount).")
        .Range(0.0f, 65536.0f);

constinit CVar<float> VolumetricCloudNearSampleSpacingVar =
    cvar::Var("render.volumetric_cloud.near_sample_spacing",
              VolumetricCloudDefaultNearSampleSpacing)
        .Help("Spacing in meters at which the cloud medium is read close to the camera. Ray march "
              "steps wider than this read several points and average them, which removes dots in "
              "thin clouds. 0 reads one point per step.")
        .Range(0.0f, 1000.0f);

constinit CVar<float> VolumetricCloudReflectionRaySampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.reflection_ray_sample_max_count",
              VolumetricCloudDefaultReflectionRaySampleMaxCount)
        .Help("Largest number of samples of primary cloud rays in reflections (UE "
              "r.VolumetricCloud.ReflectionRaySampleMaxCount).")
        .Range(0.0f, 65536.0f);

constinit CVar<int32> VolumetricCloudStepSizeOnZeroConservativeDensityVar =
    cvar::Var("render.volumetric_cloud.step_size_on_zero_conservative_density",
              static_cast<int32>(VolumetricCloudDefaultStepSizeOnZeroConservativeDensity))
        .Help("Ray march step in samples after a sample of zero conservative density (UE "
              "r.VolumetricCloud.StepSizeOnZeroConservativeDensity).")
        .Range(1, 1024);

// 볼륨 구름 추적 조명(Renderer 44.5b절 VC2 — UE r.VolumetricCloud.Shadow.ViewRaySampleMaxCount·
// EnableDistantSkyLightSampling·EnableAtmosphericLightsSampling 기본값)이다.
constinit CVar<float> VolumetricCloudShadowViewRaySampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.shadow.view_ray_sample_max_count",
              VolumetricCloudDefaultShadowViewRaySampleMaxCount)
        .Help("Largest number of samples of cloud volume shadow rays in views (UE "
              "r.VolumetricCloud.Shadow.ViewRaySampleMaxCount).")
        .Range(0.0f, 65536.0f);

// 가려진 구름 표본의 그림자 표본을 합치는 몫(Renderer 44.5g절 14항 — UE에 없음)이다.
constinit CVar<float> VolumetricCloudShadowOccludedSampleReductionVar =
    cvar::Var("render.volumetric_cloud.shadow.occluded_sample_reduction", 0.0f)
        .Help("How strongly cloud volume shadow ray samples are merged in pairs, then in fours, "
              "where the cloud in front already hides the lit sample. 0 always takes every sample.")
        .Range(0.0f, 1.0f);

// 반사·sky capture view의 구름 그림자 표본 수 최대(Renderer 44.5f절 VC6c2 — UE
// r.VolumetricCloud.Shadow.ReflectionRaySampleMaxCount 기본값)다.
constinit CVar<float> VolumetricCloudShadowReflectionRaySampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.shadow.reflection_ray_sample_max_count",
              VolumetricCloudDefaultShadowReflectionRaySampleMaxCount)
        .Help("Largest number of samples of cloud volume shadow rays in reflection and sky "
              "captures (UE r.VolumetricCloud.Shadow.ReflectionRaySampleMaxCount).")
        .Range(0.0f, 65536.0f);

constinit CVar<int32> VolumetricCloudDistantSkyLightSamplingVar =
    cvar::Var("render.volumetric_cloud.enable_distant_sky_light_sampling", 1)
        .Help("Light clouds with the distant sky light (UE "
              "r.VolumetricCloud.EnableDistantSkyLightSampling).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudAerialPerspectiveSamplingVar =
    cvar::Var("render.volumetric_cloud.enable_aerial_perspective_sampling", 1)
        .Help("Apply the aerial perspective over clouds (UE "
              "r.VolumetricCloud.EnableAerialPerspectiveSampling).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudHighQualityAerialPerspectiveVar =
    cvar::Var("render.volumetric_cloud.high_quality_aerial_perspective", 0)
        .Help("Ray march the aerial perspective over clouds at the tracing resolution instead of "
              "reading the aerial perspective volume, then apply the height fog and volumetric "
              "fog over the clouds in a separate pass (UE "
              "r.VolumetricCloud.HighQualityAerialPerspective).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudDisableComputeVar =
    cvar::Var("render.volumetric_cloud.disable_compute", 0)
        .Help("Trace volumetric clouds with the pixel shader even where the compute shader path "
              "is available (UE r.VolumetricCloud.DisableCompute).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudEmptySpaceSkippingVar =
    cvar::Var("render.volumetric_cloud.empty_space_skipping", 0)
        .Help("Before tracing volumetric clouds with the compute shader, evaluate the material's "
              "empty space skipping output on a 32 x 32 view grid of depth slices and start each "
              "ray at the first slice that may contain matter (not for reflection captures — UE "
              "r.VolumetricCloud.EmptySpaceSkipping).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudEmptySpaceSkippingVolumeDepthVar =
    cvar::Var("render.volumetric_cloud.empty_space_skipping.volume_depth",
              VolumetricCloudDefaultEmptySpaceSkippingVolumeDepthKm)
        .Help("Depth in kilometers covered by the empty space skipping slices; values below 1 "
              "are used as 1 (UE r.VolumetricCloud.EmptySpaceSkipping.VolumeDepth).")
        .Range(0.0f, 65504.0f);

constinit CVar<float> VolumetricCloudEmptySpaceSkippingStartTracingSliceBiasVar =
    cvar::Var("render.volumetric_cloud.empty_space_skipping.start_tracing_slice_bias", 0.0f)
        .Help("Slices added to the first empty space skipping slice that may contain matter "
              "before it becomes the tracing start depth (UE "
              "r.VolumetricCloud.EmptySpaceSkipping.StartTracingSliceBias).")
        .Range(-64.0f, 64.0f);

constinit CVar<int32> VolumetricCloudEmptySpaceSkippingSampleCornersVar =
    cvar::Var("render.volumetric_cloud.empty_space_skipping.sample_corners", 1)
        .Help("Also evaluate the eight corners of each empty space skipping slice cell, not only "
              "its center (UE r.VolumetricCloud.EmptySpaceSkipping.SampleCorners).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudEnableLocalLightsSamplingVar =
    cvar::Var("render.volumetric_cloud.enable_local_lights_sampling", 0)
        .Help("Light volumetric clouds with the local lights of the light grid while tracing "
              "with the compute shader (expensive, for cinematics — UE "
              "r.VolumetricCloud.EnableLocalLightsSampling).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudLocalLightsShadowSampleCountVar =
    cvar::Var("render.volumetric_cloud.local_lights.shadow_sample_count",
              VolumetricCloudDefaultLocalLightsShadowSampleCount)
        .Help("Volumetric shadow samples marched toward each local light lighting a cloud sample "
              "(used between 0 and 128 — UE r.VolumetricCloud.LocalLights.ShadowSampleCount).")
        .Range(0.0f, 65504.0f);

// 이종 볼륨(Renderer 47.5a절 HV1 — UE r.HeterogeneousVolumes.*, 기본값 같음)이다.
constinit CVar<int32> HeterogeneousVolumesVar =
    cvar::Var("render.heterogeneous_volumes", 1)
        .Help("Heterogeneous volume components are rendered when this is not 0 (UE "
              "r.HeterogeneousVolumes).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesAllowedVar =
    cvar::Var("render.heterogeneous_volumes.allowed", 1)
        .Help("Heterogeneous volumes are allowed on this platform or scalability level; 0 turns "
              "them off whatever render.heterogeneous_volumes is (UE "
              "r.HeterogeneousVolumes.Allowed).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesMaxStepCountVar =
    cvar::Var("render.heterogeneous_volumes.max_step_count", HeterogeneousVolumeDefaultMaxStepCount)
        .Help("Largest number of ray march steps per heterogeneous volume ray; the step grows "
              "when the bounds diagonal needs more (UE r.HeterogeneousVolumes.MaxStepCount).")
        .Range(1, 65536);

constinit CVar<float> HeterogeneousVolumesStepSizeVar =
    cvar::Var("render.heterogeneous_volumes.step_size", -1.0f)
        .Help("Ray march step size in local units; 0 or less derives it from the voxel size (UE "
              "r.HeterogeneousVolumes.StepSize).")
        .Range(-1.0f, 1.0e6f);

constinit CVar<float> HeterogeneousVolumesShadowStepSizeVar =
    cvar::Var("render.heterogeneous_volumes.shadow_step_size", -1.0f)
        .Help("Shadow ray march step size in local units; 0 or less derives it from the voxel "
              "size (UE r.HeterogeneousVolumes.ShadowStepSize).")
        .Range(-1.0f, 1.0e6f);

constinit CVar<float> HeterogeneousVolumesMaxTraceDistanceVar =
    cvar::Var("render.heterogeneous_volumes.max_trace_distance",
              HeterogeneousVolumeDefaultMaxTraceDistance)
        .Help("Largest view ray distance in centimeters through heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.MaxTraceDistance).")
        .Range(0.0f, 1.0e9f);

constinit CVar<float> HeterogeneousVolumesMaxShadowTraceDistanceVar =
    cvar::Var("render.heterogeneous_volumes.max_shadow_trace_distance",
              HeterogeneousVolumeDefaultMaxTraceDistance)
        .Help("Largest shadow ray distance in centimeters through heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.MaxShadowTraceDistance).")
        .Range(0.0f, 1.0e9f);

constinit CVar<int32> HeterogeneousVolumesJitterVar =
    cvar::Var("render.heterogeneous_volumes.jitter", 1)
        .Help("Jitter the first ray march sample with blue noise (UE "
              "r.HeterogeneousVolumes.Jitter).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesLightTypeDirectionalVar =
    cvar::Var("render.heterogeneous_volumes.light_type.directional", 1)
        .Help("Directional lights light heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.LightType.Directional).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesLightTypePointVar =
    cvar::Var("render.heterogeneous_volumes.light_type.point", 1)
        .Help("Point lights light heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.LightType.Point).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesLightTypeSpotVar =
    cvar::Var("render.heterogeneous_volumes.light_type.spot", 1)
        .Help("Spot lights light heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.LightType.Spot).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesLightTypeRectVar =
    cvar::Var("render.heterogeneous_volumes.light_type.rect", 1)
        .Help("Rect lights light heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.LightType.Rect).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesScalabilityVar =
    cvar::Var("render.heterogeneous_volumes.scalability", HeterogeneousVolumeScalabilityCinematic)
        .Help("Heterogeneous volume scalability: 0 Low, 1 High, 2 Epic, 3 Cinematic; below "
              "Cinematic the lighting cache always stores in-scattering (UE "
              "r.HeterogeneousVolumes.Scalability).")
        .Range(0, 3);

constinit CVar<int32> HeterogeneousVolumesLightingCacheVar =
    cvar::Var("render.heterogeneous_volumes.lighting_cache", 2)
        .Help("Heterogeneous volume lighting cache: 0 off, 1 light transmittance (deprecated in "
              "UE), 2 in-scattering; honoured at Cinematic scalability only (UE "
              "r.HeterogeneousVolumes.LightingCache).")
        .Range(0, 2);

constinit CVar<float> HeterogeneousVolumesLightingCacheDownsampleFactorVar =
    cvar::Var("render.heterogeneous_volumes.lighting_cache.downsample_factor", 0.0f)
        .Help("Overrides the per-volume lighting cache downsample factor when above 0 (UE "
              "r.HeterogeneousVolumes.LightingCache.DownsampleFactor).")
        .Range(0.0f, 1024.0f);

constinit CVar<int32> HeterogeneousVolumesLightingCacheBoundsCullingVar =
    cvar::Var("render.heterogeneous_volumes.lighting_cache.bounds_culling", 1)
        .Help("Limit each local light's lighting cache pass to the voxels inside its bounding "
              "sphere (UE r.HeterogeneousVolumes.LightingCache.BoundsCulling).")
        .Range(0, 1);

// 이종 볼륨 화면 기능(Renderer 47.5d절 HV5 — UE r.HeterogeneousVolumes.*, 기본값 같음)이다.
constinit CVar<int32> HeterogeneousVolumesHeightFogVar =
    cvar::Var("render.heterogeneous_volumes.height_fog", 1)
        .Help("Apply height fog to heterogeneous volumes (UE r.HeterogeneousVolumes.HeightFog).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesVolumetricFogVar =
    cvar::Var("render.heterogeneous_volumes.volumetric_fog", 1)
        .Help("Apply volumetric fog to heterogeneous volumes (UE "
              "r.HeterogeneousVolumes.VolumetricFog).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesApplyFogInscatteringVar =
    cvar::Var("render.heterogeneous_volumes.apply_fog_inscattering", 2)
        .Help("Fog in-scattering on heterogeneous volumes: 0 off, 1 reference, 2 linear "
              "approximation; honoured at Cinematic scalability only (UE "
              "r.HeterogeneousVolumes.ApplyFogInscattering).")
        .Range(0, 2);

constinit CVar<int32> HeterogeneousVolumesDepthSortVar =
    cvar::Var("render.heterogeneous_volumes.depth_sort", 1)
        .Help("Draw heterogeneous volumes nearest first by bounds centre (UE "
              "r.HeterogeneousVolumes.DepthSort).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesClodVar =
    cvar::Var("render.heterogeneous_volumes.clod", 1)
        .Help("Scale heterogeneous volume ray-march steps by continuous level of detail (UE "
              "r.HeterogeneousVolumes.CLOD).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesClodBiasVar =
    cvar::Var("render.heterogeneous_volumes.clod.bias", 0.0f)
        .Help("Bias added to the heterogeneous volume level of detail; above 0 is coarser (UE "
              "r.HeterogeneousVolumes.CLOD.Bias).")
        .Range(-64.0f, 64.0f);

constinit CVar<float> HeterogeneousVolumesDownsampleFactorVar =
    cvar::Var("render.heterogeneous_volumes.downsample_factor", 1.0f)
        .Help("Render heterogeneous volumes at the view size divided by this factor, truncated "
              "to 1-8 (UE r.HeterogeneousVolumes.DownsampleFactor).")
        .Range(0.0f, 64.0f);

constinit CVar<int32> HeterogeneousVolumesUpsampleVar =
    cvar::Var("render.heterogeneous_volumes.upsample", 2)
        .Help("Heterogeneous volume iterative upsampling: 0 off, 1 nearest, 2 bilinear (UE "
              "r.HeterogeneousVolumes.Upsample).")
        .Range(0, 2);

constinit CVar<int32> HeterogeneousVolumesFilterVar =
    cvar::Var("render.heterogeneous_volumes.filter", 2)
        .Help("Heterogeneous volume upsampling filter: 0 off, 1 bilateral, 2 Gaussian 3x3, 3 "
              "Gaussian 5x5 (UE r.HeterogeneousVolumes.Filter).")
        .Range(0, 3);

constinit CVar<int32> HeterogeneousVolumesFilterWidthVar =
    cvar::Var("render.heterogeneous_volumes.filter.width", 3)
        .Help("Bilateral filter width for heterogeneous volume upsampling, clamped to 0-11 (UE "
              "r.HeterogeneousVolumes.Filter.Width).")
        .Range(0, 64);

constinit CVar<int32> HeterogeneousVolumesVelocityVar =
    cvar::Var("render.heterogeneous_volumes.velocity", 0)
        .Help("Write heterogeneous volume velocity into the scene velocity target at Cinematic "
              "scalability (UE r.HeterogeneousVolumes.Velocity).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesStochasticFilteringVar =
    cvar::Var("render.heterogeneous_volumes.stochastic_filtering", 3)
        .Help("Stochastic filtering kernel for offline renders: 0 off, 1 constant, 2 linear, 3 "
              "cubic (UE r.HeterogeneousVolumes.StochasticFiltering).")
        .Range(0, 3);

// 이종 볼륨 그림자(Renderer 47.5e절 HV6a — UE r.HeterogeneousVolumes.Shadows.*, 기본값 같음)다.
constinit CVar<int32> HeterogeneousVolumesShadowsVar =
    cvar::Var("render.heterogeneous_volumes.shadows", 0)
        .Help("Heterogeneous volumes cast shadows onto opaque surfaces and translucency (UE "
              "r.HeterogeneousVolumes.Shadows).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesShadowsTypeVar =
    cvar::Var("render.heterogeneous_volumes.shadows.type", 1)
        .Help("Heterogeneous volume shadow map type: 0 adaptive volumetric shadow map, 1 Beer "
              "shadow map (UE r.HeterogeneousVolumes.Shadows.Type).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesShadowsResolutionVar =
    cvar::Var("render.heterogeneous_volumes.shadows.resolution", 512)
        .Help("Heterogeneous volume shadow map resolution, clamped to 1-2048 (UE "
              "r.HeterogeneousVolumes.Shadows.Resolution).")
        .Range(1, 4096);

constinit CVar<int32> HeterogeneousVolumesShadowsPrecisionVar =
    cvar::Var("render.heterogeneous_volumes.shadows.precision", 0)
        .Help("Heterogeneous volume shadow map precision: 0 16-bit, 1 32-bit (UE "
              "r.HeterogeneousVolumes.Shadows.Precision).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesShadowsNearClippingDistanceVar =
    cvar::Var("render.heterogeneous_volumes.shadows.near_clipping_distance", 1.0f)
        .Help("Near plane distance (cm) of point, rect and spot heterogeneous volume shadow "
              "projections (UE r.HeterogeneousVolumes.Shadows.NearClippingDistance).")
        .Range(0.001f, 100000.0f);

constinit CVar<int32> HeterogeneousVolumesShadowsCascadesVar =
    cvar::Var("render.heterogeneous_volumes.shadows.cascades", 1)
        .Help("Directional light heterogeneous volume shadow cascades: 0 off, 1 view frustums, 2 "
              "clipmaps about the camera, 3 auto-fit to the volumes (UE "
              "r.HeterogeneousVolumes.Shadows.Cascades).")
        .Range(0, 3);

constinit CVar<int32> HeterogeneousVolumesShadowsCascadesPixelSnappingVar =
    cvar::Var("render.heterogeneous_volumes.shadows.cascades.pixel_snapping", 16)
        .Help("Cascade quantization unit in shadow map pixels (UE "
              "r.HeterogeneousVolumes.Shadows.Cascades.PixelSnapping).")
        .Range(0, 4096);

constinit CVar<int32> HeterogeneousVolumesShadowsLightTypeDirectionalVar =
    cvar::Var("render.heterogeneous_volumes.shadows.light_type.directional", 1)
        .Help("Directional lights get heterogeneous volume shadows (UE "
              "r.HeterogeneousVolumes.Shadows.LightType.Directional).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesShadowsLightTypePointVar =
    cvar::Var("render.heterogeneous_volumes.shadows.light_type.point", 1)
        .Help("Point lights get heterogeneous volume shadows (UE "
              "r.HeterogeneousVolumes.Shadows.LightType.Point).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesShadowsLightTypeSpotVar =
    cvar::Var("render.heterogeneous_volumes.shadows.light_type.spot", 1)
        .Help("Spot lights get heterogeneous volume shadows (UE "
              "r.HeterogeneousVolumes.Shadows.LightType.Spot).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesShadowsLightTypeRectVar =
    cvar::Var("render.heterogeneous_volumes.shadows.light_type.rect", 1)
        .Help("Rect lights get heterogeneous volume shadows (UE "
              "r.HeterogeneousVolumes.Shadows.LightType.Rect).")
        .Range(0, 1);

// AVSM(Renderer 47.5e절 HV6b — UE 같은 이름·기본값)이다.
constinit CVar<int32> HeterogeneousVolumesShadowsMaxSampleCountVar =
    cvar::Var("render.heterogeneous_volumes.shadows.max_sample_count", 8)
        .Help("Maximum samples per pixel of an adaptive volumetric shadow map, clamped to 2-64 "
              "(UE r.HeterogeneousVolumes.Shadows.MaxSampleCount).")
        .Range(1, 1024);

constinit CVar<float> HeterogeneousVolumesShadowsAbsoluteErrorThresholdVar =
    cvar::Var("render.heterogeneous_volumes.shadows.absolute_error_threshold", 0.0f)
        .Help("Absolute transmittance error above which an adaptive volumetric shadow map adds a "
              "sample (UE r.HeterogeneousVolumes.Shadows.AbsoluteErrorThreshold).")
        .Range(0.0f, 1.0f);

constinit CVar<float> HeterogeneousVolumesShadowsRelativeErrorThresholdVar =
    cvar::Var("render.heterogeneous_volumes.shadows.relative_error_threshold", 0.05f)
        .Help("Relative transmittance error above which an adaptive volumetric shadow map adds a "
              "sample (UE r.HeterogeneousVolumes.Shadows.RelativeErrorThreshold).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> HeterogeneousVolumesShadowsUseAvsmCompressionVar =
    cvar::Var("render.heterogeneous_volumes.shadows.use_avsm_compression", 1)
        .Help("A full adaptive volumetric shadow map pixel replaces its lowest-error sample "
              "instead of its last one (UE r.HeterogeneousVolumes.Shadows.UseAVSMCompression).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesLightingCacheUseAvsmVar =
    cvar::Var("render.heterogeneous_volumes.lighting_cache.use_avsm", 0)
        .Help("Heterogeneous volume self-shadowing reads the volume shadow maps instead of "
              "marching shadow rays (UE r.HeterogeneousVolumes.LightingCache.UseAVSM).")
        .Range(0, 1);

// 반투명 합성(Renderer 47.5e절 HV6c1 — UE 같은 이름·기본값)이다.
constinit CVar<int32> TranslucencyHeterogeneousVolumesVar =
    cvar::Var("render.translucency.heterogeneous_volumes", 0)
        .Help("Composite heterogeneous volumes with translucency: translucent surfaces read a "
              "camera transmittance map of the volumes (UE r.Translucency.HeterogeneousVolumes).")
        .Range(0, 1);

constinit CVar<int32> TranslucencyHeterogeneousVolumesTypeVar =
    cvar::Var("render.translucency.heterogeneous_volumes.type", 1)
        .Help("Camera map type for compositing heterogeneous volumes with translucency: 0 "
              "adaptive volumetric shadow map, 1 Beer shadow map (UE "
              "r.Translucency.HeterogeneousVolumes.Type).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesCompositionVar =
    cvar::Var("render.heterogeneous_volumes.composition", 0)
        .Help("Heterogeneous volume composition order when composited with translucency: 0 "
              "before translucency, 1 after; without translucency compositing volumes always "
              "compose after translucency (UE r.HeterogeneousVolumes.Composition).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesRefractionUseAvsmVar =
    cvar::Var("render.heterogeneous_volumes.composite_with_translucency.refraction.use_avsm", 1)
        .Help("Refraction is accumulated only where the heterogeneous volume camera map "
              "transmittance reaches the threshold (UE "
              "r.HeterogeneousVolumes.CompositeWithTranslucency.Refraction.UseAVSM).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesRefractionTransmittanceThresholdVar =
    cvar::Var("render.heterogeneous_volumes.composite_with_translucency.refraction."
              "transmittance_threshold",
              0.9f)
        .Help("Minimum heterogeneous volume camera map transmittance at which refraction is "
              "accumulated (UE "
              "r.HeterogeneousVolumes.CompositeWithTranslucency.Refraction."
              "TransmittanceThreshold).")
        .Range(0.0f, 1.0f);

// AVSM 카메라 맵·겹친 볼륨(Renderer 47.5e절 HV6c2 — UE 같은 이름·기본값)이다.
constinit CVar<int32> HeterogeneousVolumesShadowsCameraDownsampleFactorVar =
    cvar::Var("render.heterogeneous_volumes.shadows.camera_downsample_factor", 2)
        .Help("Downsample factor of the adaptive volumetric camera map used to composite "
              "heterogeneous volumes with translucency (UE "
              "r.HeterogeneousVolumes.Shadows.CameraDownsampleFactor).")
        .Range(1, 16);

constinit CVar<int32> HeterogeneousVolumesShadowsUseCameraSceneDepthVar =
    cvar::Var("render.heterogeneous_volumes.shadows.use_camera_scene_depth", 0)
        .Help("The adaptive volumetric camera map stops its rays at the opaque scene depth (UE "
              "r.HeterogeneousVolumes.Shadows.UseCameraSceneDepth).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesSupportOverlappingVolumesVar =
    cvar::Var("render.heterogeneous_volumes.support_overlapping_volumes", 0)
        .Help("Heterogeneous volumes read their transmittance from the adaptive volumetric "
              "camera map so overlapping volumes attenuate each other; needs compositing with "
              "translucency of type 0 (UE r.HeterogeneousVolumes.SupportOverlappingVolumes).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesPreshadingVar =
    cvar::Var("render.heterogeneous_volumes.preshading", 0)
        .Help("Evaluates the material into a canonical preshaded volume before rendering the "
              "result (UE r.HeterogeneousVolumes.Preshading).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesPreshadingClodVar =
    cvar::Var("render.heterogeneous_volumes.preshading.clod", 1)
        .Help("Preshading resolution: 1 divides the volume resolution by the continuous level of "
              "detail factor, 2 uses the lighting cache resolution, otherwise the volume "
              "resolution (UE r.HeterogeneousVolumes.Preshading.CLOD).");

constinit CVar<int32> HeterogeneousVolumesPreshadingPixelFormatVar =
    cvar::Var("render.heterogeneous_volumes.preshading.pixel_format", 2)
        .Help(
            "Pixel format of the preshaded volumes: 0 R16Float, 1 or 2 R11G11B10Float, 3 "
            "RGBA16Float; other values use 2 (UE r.HeterogeneousVolumes.Preshading.PixelFormat).");

constinit CVar<int32> HeterogeneousVolumesVolumeResolutionXVar =
    cvar::Var("render.heterogeneous_volumes.volume_resolution.x", 0)
        .Help("Overrides the preshading and lighting volume resolution in X; 0 uses the volume "
              "resolution (UE r.HeterogeneousVolumes.VolumeResolution.X).");

constinit CVar<int32> HeterogeneousVolumesVolumeResolutionYVar =
    cvar::Var("render.heterogeneous_volumes.volume_resolution.y", 0)
        .Help("Overrides the preshading and lighting volume resolution in Y; 0 uses the volume "
              "resolution (UE r.HeterogeneousVolumes.VolumeResolution.Y).");

constinit CVar<int32> HeterogeneousVolumesVolumeResolutionZVar =
    cvar::Var("render.heterogeneous_volumes.volume_resolution.z", 0)
        .Help("Overrides the preshading and lighting volume resolution in Z; 0 uses the volume "
              "resolution (UE r.HeterogeneousVolumes.VolumeResolution.Z).");

constinit CVar<int32> HeterogeneousVolumesShadowsPipelineVar =
    cvar::Var("render.heterogeneous_volumes.shadows.pipeline", 0)
        .Help(
            "Shadow pipeline: 0 marches the volume materials for every light and camera map, 1 "
            "builds a voxel grid once and marches it (UE r.HeterogeneousVolumes.Shadows.Pipeline).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesShadowsStepSizeVar =
    cvar::Var("render.heterogeneous_volumes.shadows.step_size", 2.0f)
        .Help("Step size in world units of the voxel grid light and camera map march; values below "
              "0.01 use 0.01 (UE r.HeterogeneousVolumes.Shadows.StepSize).");

constinit CVar<float> HeterogeneousVolumesShadowsShadingRateVar =
    cvar::Var("render.heterogeneous_volumes.shadows.shading_rate", 1.0f)
        .Help("Voxel grid shading rate inside the view frustum; values below 0.1 use 0.1 (UE "
              "r.HeterogeneousVolumes.Shadows.ShadingRate).");

constinit CVar<int32> HeterogeneousVolumesShadowsOutOfFrustumShadingRateVar =
    cvar::Var("render.heterogeneous_volumes.shadows.out_of_frustum_shading_rate", 2)
        .Help("Voxel grid shading rate outside the view frustum (UE "
              "r.HeterogeneousVolumes.Shadows.OutOfFrustumShadingRate).");

constinit CVar<int32> HeterogeneousVolumesShadowsJitterVar =
    cvar::Var("render.heterogeneous_volumes.shadows.jitter", 0)
        .Help("Jitters the voxel grid rasterization samples with blue noise (UE "
              "r.HeterogeneousVolumes.Shadows.Jitter).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesOrthoGridVar =
    cvar::Var("render.heterogeneous_volumes.ortho_grid", 1)
        .Help("Builds the orthographic voxel grid for the voxel grid shadow pipeline (UE "
              "r.HeterogeneousVolumes.OrthoGrid).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesOrthoGridMaxBottomLevelMemoryVar =
    cvar::Var("render.heterogeneous_volumes.ortho_grid.max_bottom_level_memory_in_megabytes", 128)
        .Help("Memory of each bottom level voxel buffer in megabytes; values below 1 use 1 (UE "
              "r.HeterogeneousVolumes.OrthoGrid.MaxBottomLevelMemoryInMegabytes).");

constinit CVar<int32> HeterogeneousVolumesBottomLevelGridResolutionVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.bottom_level_grid.resolution", 4)
        .Help("Bottom level voxel grid resolution per cell, clamped to 1-4 (UE "
              "r.HeterogeneousVolumes.Tessellation.BottomLevelGrid.Resolution).");

constinit CVar<int32> HeterogeneousVolumesHomogeneousAggregationVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.bottom_level_grid.homogeneous_aggregation",
              1)
        .Help("Stores a homogeneous bottom level cell as one voxel (UE "
              "r.HeterogeneousVolumes.Tessellation.BottomLevelGrid.HomogeneousAggregation).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesHomogeneousAggregationThresholdVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.bottom_level_grid."
              "homogeneous_aggregation_threshold",
              1.0e-3f)
        .Help("Relative standard error below which a bottom level cell is homogeneous (UE "
              "r.HeterogeneousVolumes.Tessellation.BottomLevelGrid.HomogeneousAggregationThreshold"
              ").");

constinit CVar<int32> HeterogeneousVolumesIndirectionGridVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.indirection_grid", 1)
        .Help("Adds an indirection level between the top and bottom voxel grids (UE "
              "r.HeterogeneousVolumes.Tessellation.IndirectionGrid).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesIndirectionGridResolutionVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.indirection_grid.resolution", 4)
        .Help("Indirection voxel grid resolution per cell, clamped to 1-4 (UE "
              "r.HeterogeneousVolumes.Tessellation.IndirectionGrid.Resolution).");

constinit CVar<float> HeterogeneousVolumesMinimumVoxelSizeInFrustumVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.minimum_voxel_size_in_frustum", 0.1f)
        .Help("Smallest voxel grid voxel inside the view frustum in world units; values below "
              "0.01 use 0.01 (UE r.HeterogeneousVolumes.Tessellation.MinimumVoxelSizeInFrustum).");

constinit CVar<float> HeterogeneousVolumesMinimumVoxelSizeOutsideFrustumVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.minimum_voxel_size_outside_frustum",
              100.0f)
        .Help("Smallest voxel grid voxel outside the view frustum in world units; values below "
              "0.01 use 0.01 (UE "
              "r.HeterogeneousVolumes.Tessellation.MinimumVoxelSizeOutsideFrustum).");

constinit CVar<int32> HeterogeneousVolumesMajorantGridVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.majorant_grid", 1)
        .Help("Builds a majorant grid (largest extinction per top level voxel grid cell) after "
              "the voxel grid (UE r.HeterogeneousVolumes.Tessellation.MajorantGrid).")
        .Range(0, 1);

constinit CVar<int32> HeterogeneousVolumesMajorantGridMaxVar =
    cvar::Var("render.heterogeneous_volumes.tessellation.majorant_grid.max", 0)
        .Help("Reduces the majorant grid to its largest value and stores it in the first cell "
              "(UE r.HeterogeneousVolumes.Tessellation.MajorantGrid.Max).")
        .Range(0, 1);

// 이종 볼륨의 간접광(Renderer 47.5h절 HV4 — UE r.HeterogeneousVolumes.IndirectLighting·
// AmbientOcclusion, 기본값 같음)이다.
constinit CVar<float> HeterogeneousVolumesIndirectLightingVar =
    cvar::Var("render.heterogeneous_volumes.indirect_lighting", 0.0f)
        .Help("Scale of the Radia indirect light heterogeneous volumes scatter; 0 turns it off "
              "(UE r.HeterogeneousVolumes.IndirectLighting).")
        .Range(0.0f, 1000.0f);

constinit CVar<int32> HeterogeneousVolumesIndirectLightingModeVar =
    cvar::Var("render.heterogeneous_volumes.indirect_lighting.mode", 0)
        .Help("Where heterogeneous volumes add indirect light at Cinematic scalability: 0 off, 1 "
              "in the lighting cache, 2 in the single scattering pass; Epic always uses the "
              "lighting cache (UE r.HeterogeneousVolumes.IndirectLighting.Mode).")
        .Range(0, 2);

constinit CVar<int32> HeterogeneousVolumesAmbientOcclusionVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion", 0)
        .Help("Darken the indirect light of heterogeneous volumes by the volume itself (UE "
              "r.HeterogeneousVolumes.AmbientOcclusion).")
        .Range(0, 1);

constinit CVar<float> HeterogeneousVolumesAmbientOcclusionDownsampleFactorVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion.downsample_factor", 4.0f)
        .Help("Volume resolution divided by this factor is the ambient occlusion resolution (UE "
              "r.HeterogeneousVolumes.AmbientOcclusion.DownsampleFactor).")
        .Range(0.125f, 32.0f);

constinit CVar<int32> HeterogeneousVolumesAmbientOcclusionRayCountXVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion.ray_count.x", 4)
        .Help("Ambient occlusion rays per voxel are ray_count.x times ray_count.y (UE "
              "r.HeterogeneousVolumes.AmbientOcclusion.RayCount.X).")
        .Range(1, 8);

constinit CVar<int32> HeterogeneousVolumesAmbientOcclusionRayCountYVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion.ray_count.y", 4)
        .Help("Ambient occlusion rays per voxel are ray_count.x times ray_count.y (UE "
              "r.HeterogeneousVolumes.AmbientOcclusion.RayCount.Y).")
        .Range(1, 8);

constinit CVar<float> HeterogeneousVolumesAmbientOcclusionMaxTraceDistanceVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion.max_trace_distance", 1000.0f)
        .Help("Length of an ambient occlusion ray in centimeters; the shadow trace distance "
              "limits it (UE r.HeterogeneousVolumes.AmbientOcclusion.MaxTraceDistance).")
        .Range(0.0f, 1.0e6f);

constinit CVar<int32> HeterogeneousVolumesAmbientOcclusionMaxStepCountVar =
    cvar::Var("render.heterogeneous_volumes.ambient_occlusion.max_step_count", 64)
        .Help("Maximum number of steps of an ambient occlusion ray; the ray-march step count "
              "limits it (UE r.HeterogeneousVolumes.AmbientOcclusion.MaxStepCount).")
        .Range(1, 4096);

constinit CVar<int32> HeterogeneousVolumesDebugVar =
    cvar::Var("render.heterogeneous_volumes.debug", 0)
        .Help("Draws the voxel grid transmittance instead of the heterogeneous volumes: 1 DDA, 2 "
              "sample marching, 3 majorant marching, 4 maximum majorant marching, 5 majorant DDA "
              "with sample marching, 6 delta tracking, 7 ratio tracking, 8 spectral ratio "
              "tracking, 9 majorant DDA with delta tracking (UE r.HeterogeneousVolumes.Debug).");

constinit CVar<int32> VolumetricCloudApplyFogLateVar =
    cvar::Var("render.volumetric_cloud.apply_fog_late", 1)
        .Help("Apply the height fog, local fog volumes and volumetric fog over clouds when "
              "composing them instead of while tracing (volumetric render target mode 0 only — UE "
              "r.VolumetricCloud.ApplyFogLate).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudApplyFogLateCloudOnTranslucentVar =
    cvar::Var("render.volumetric_cloud.apply_fog_late.cloud_on_translucent", 0)
        .Help("When the fog is applied late over clouds, also write a fogged copy of the "
              "reconstructed clouds for translucent materials with cloud fogging to read (UE "
              "r.VolumetricCloud.ApplyFogLate.CloudOnTranslucent).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudSoftBlendingDistanceOnTranslucentVar =
    cvar::Var("render.volumetric_cloud.soft_blending_distance_on_translucent",
              VolumetricCloudDefaultSoftBlendingDistanceOnTranslucentKm)
        .Help("Distance in kilometers behind the cloud front over which translucent materials "
              "with cloud fogging blend in the clouds in front of them (UE "
              "r.VolumetricCloud.SoftBlendingDistanceOnTranslucent).")
        .Range(0.0f, 65504.0f);

constinit CVar<int32> VolumetricCloudApplyFogOnAllPixelVar =
    cvar::Var("render.volumetric_cloud.apply_fog_on_all_pixel", 0)
        .Help("Apply the fog and aerial perspective on every traced pixel, also where no cloud "
              "was hit (UE r.VolumetricCloud.ApplyFogOnAllPixel).")
        .Range(0, 1);

constinit CVar<int32> VolumetricCloudAtmosphericLightsSamplingVar =
    cvar::Var("render.volumetric_cloud.enable_atmospheric_lights_sampling", 1)
        .Help("Light clouds with the atmosphere sun lights (UE "
              "r.VolumetricCloud.EnableAtmosphericLightsSampling).")
        .Range(0, 1);

// 구름 불투명 그림자(Renderer 44.5d절 VC4b2 — UE
// r.VolumetricCloud.Shadow.SampleAtmosphericLightShadowmap·r.SkyAtmosphere.SampleLightShadowmap
// 기본값)다.
constinit CVar<int32> VolumetricCloudSampleAtmosphericLightShadowmapVar =
    cvar::Var("render.volumetric_cloud.shadow.sample_atmospheric_light_shadowmap", 1)
        .Help("Shadow volumetric clouds with the whole-scene shadow of atmosphere sun light 0 "
              "when that light casts shadows on clouds (UE "
              "r.VolumetricCloud.Shadow.SampleAtmosphericLightShadowmap).")
        .Range(0, 1);

constinit CVar<int32> SkyAtmosphereSampleLightShadowmapVar =
    cvar::Var("render.sky_atmosphere.sample_light_shadowmap", 1)
        .Help("Start the bounds of the last shadow cascade of a light that casts shadows on "
              "clouds at the view near plane, so clouds can sample it (UE "
              "r.SkyAtmosphere.SampleLightShadowmap).")
        .Range(0, 1);

// 반투명·물 정점 구름 그림자(Renderer 44.5d절 VC4b3b — UE
// r.SupportCloudShadowOnForwardLitTranslucent· r.Water.SingleLayerWater.SupportCloudShadow, 둘 다
// 읽기 전용 기본 0)다. 프로젝트 셰이더 define 경로가 없어 시작 때 정하는 BootCVar로 두고 셰이더는
// 상수 마커로 켜고 끈다.
constinit cvar::BootCVar<int32> SupportCloudShadowOnForwardLitTranslucentVar =
    cvar::Boot("render.support_cloud_shadow_on_forward_lit_translucent", 0)
        .Help("Shadow forward lit translucent surfaces with the volumetric cloud shadow map of "
              "the main directional light, sampled per vertex (UE "
              "r.SupportCloudShadowOnForwardLitTranslucent).")
        .Range(0, 1);

constinit cvar::BootCVar<int32> SingleLayerWaterSupportCloudShadowVar =
    cvar::Boot("render.water.single_layer_water.support_cloud_shadow", 0)
        .Help("Shadow single layer water with the volumetric cloud shadow map of the main "
              "directional light, sampled per vertex (UE "
              "r.Water.SingleLayerWater.SupportCloudShadow).")
        .Range(0, 1);

// 볼륨 렌더 타깃(Renderer 44.5c절 VC3 — UE r.VolumetricRenderTarget.Mode·
// MinimumDistanceKmToEnableReprojection·ReprojectionBoxConstraint 기본값)이다.
constinit CVar<int32> VolumetricRenderTargetModeVar =
    cvar::Var("render.volumetric_render_target.mode",
              static_cast<int32>(VolumetricRenderTargetDefaultMode))
        .Help("Volumetric render target mode: 0 traces clouds at quarter resolution and "
              "reconstructs half resolution with history, 1 traces at half resolution, 2 traces "
              "a quarter of the full resolution reconstruction with history, 3 traces at full "
              "resolution (UE r.VolumetricRenderTarget.Mode).")
        .Range(0, 3);

// Mode 2 재구성 크기 배율(Renderer 44.5g절 VC8e1 — UE r.VolumetricRenderTarget.Scale)이다.
constinit CVar<float> VolumetricRenderTargetScaleVar =
    cvar::Var("render.volumetric_render_target.scale", VolumetricRenderTargetDefaultScale)
        .Help("Scale of the volumetric render target reconstruction, used by mode 2 only (UE "
              "r.VolumetricRenderTarget.Scale).")
        .Range(VolumetricRenderTargetMinScale, 1.0f);

constinit CVar<float> VolumetricRenderTargetMinDistanceKmToEnableReprojectionVar =
    cvar::Var("render.volumetric_render_target.min_distance_km_to_enable_reprojection",
              VolumetricRenderTargetDefaultMinDistanceKmToEnableReprojection)
        .Help("Smallest cloud front depth in kilometers whose history is reprojected (UE "
              "r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection).")
        .Range(0.0f, 65504.0f);

constinit CVar<float> VolumetricRenderTargetMinDistanceKmToDisableDisocclusionVar =
    cvar::Var("render.volumetric_render_target.min_distance_km_to_disable_disocclusion",
              VolumetricRenderTargetDefaultMinDistanceKmToDisableDisocclusion)
        .Help("Distance in kilometers from which the min/max depth cloud reconstruction and "
              "composition stop testing disocclusion and upsample bilinearly (UE "
              "r.VolumetricRenderTarget.MinimumDistanceKmToDisableDisoclusion).")
        .Range(0.0f, 65504.0f);

constinit CVar<int32> VolumetricRenderTargetReprojectionBoxConstraintVar =
    cvar::Var("render.volumetric_render_target.reprojection_box_constraint", 0)
        .Help("Clamp reprojected cloud history to the neighborhood of the new samples (UE "
              "r.VolumetricRenderTarget.ReprojectionBoxConstraint).")
        .Range(0, 1);

// 구름 그림자 맵(Renderer 44.5d절 VC4 — UE r.VolumetricCloud.ShadowMap.* 기본값,
// VolumetricCloudRendering.cpp:168–218)이다. UE TemporalFiltering.LightRotationCutHistory는 UE에서
// history가 늘 무효라 효과가 없어 두지 않는다.
constinit CVar<int32> VolumetricCloudShadowMapVar =
    cvar::Var("render.volumetric_cloud.shadow_map", 1)
        .Help("Render the volumetric cloud shadow map of atmosphere sun lights that cast cloud "
              "shadows (UE r.VolumetricCloud.ShadowMap).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudShadowMapSnapLengthVar =
    cvar::Var("render.volumetric_cloud.shadow_map.snap_length",
              VolumetricCloudShadowMapDefaultSnapLength)
        .Help("Snapping size in kilometers of the cloud shadow map position (UE "
              "r.VolumetricCloud.ShadowMap.SnapLength).")
        .Range(0.001f, 65504.0f);

constinit CVar<int32> VolumetricCloudShadowMapSnapToPixelGridVar =
    cvar::Var("render.volumetric_cloud.shadow_map.snap_to_pixel_grid", 1)
        .Help("Snap the world origin to the cloud shadow map pixel grid (UE "
              "r.VolumetricCloud.ShadowMap.SnapToPixelGrid).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudShadowMapRaySampleMaxCountVar =
    cvar::Var("render.volumetric_cloud.shadow_map.ray_sample_max_count",
              VolumetricCloudShadowMapDefaultRaySampleMaxCount)
        .Help("Largest number of samples of cloud shadow map rays (UE "
              "r.VolumetricCloud.ShadowMap.RaySampleMaxCount).")
        .Range(0.0f, 65536.0f);

constinit CVar<float> VolumetricCloudShadowMapLightDistanceOverrideVar =
    cvar::Var("render.volumetric_cloud.shadow_map.light_distance_override", 0.0f)
        .Help("Light distance from the ground in kilometers of the cloud shadow map when above "
              "zero (UE r.VolumetricCloud.ShadowMap.LightDistanceOverride).")
        .Range(0.0f, VolumetricCloudShadowMapMaxLightDistanceOverride);

constinit CVar<float> VolumetricCloudShadowMapRaySampleHorizonMultiplierVar =
    cvar::Var("render.volumetric_cloud.shadow_map.ray_sample_horizon_multiplier",
              VolumetricCloudShadowMapDefaultRaySampleHorizonMultiplier)
        .Help("Sample count multiplier of cloud shadow map rays when the light reaches the "
              "horizon (UE r.VolumetricCloud.ShadowMap.RaySampleHorizonMultiplier).")
        .Range(0.0f, 65536.0f);

constinit CVar<int32> VolumetricCloudShadowMapMaxResolutionVar =
    cvar::Var("render.volumetric_cloud.shadow_map.max_resolution",
              static_cast<int32>(VolumetricCloudShadowMapDefaultMaxResolution))
        .Help("Largest resolution of the cloud shadow map (UE "
              "r.VolumetricCloud.ShadowMap.MaxResolution).")
        .Range(1, static_cast<int32>(VolumetricCloudShadowMapMaxResolutionLimit));

constinit CVar<int32> VolumetricCloudShadowMapSpatialFilteringVar =
    cvar::Var("render.volumetric_cloud.shadow_map.spatial_filtering",
              static_cast<int32>(VolumetricCloudShadowMapDefaultSpatialFiltering))
        .Help("Number of 2x2 downsampling blur passes of the cloud shadow map (UE "
              "r.VolumetricCloud.ShadowMap.SpatialFiltering).")
        .Range(0, static_cast<int32>(VolumetricCloudShadowMapMaxSpatialFiltering));

constinit CVar<float> VolumetricCloudShadowMapTemporalNewFrameWeightVar =
    cvar::Var("render.volumetric_cloud.shadow_map.temporal_filtering.new_frame_weight", 1.0f)
        .Help("Below one, traces the cloud shadow map at half resolution with a rotating pixel "
              "offset (UE r.VolumetricCloud.ShadowMap.TemporalFiltering.NewFrameWeight).")
        .Range(0.0f, 1.0f);

// 구름 sky AO 맵(Renderer 44.5e절 VC5 — UE r.VolumetricCloud.SkyAO.* 기본값,
// VolumetricCloudRendering.cpp:138–166)이다. UE SkyAO.Debug(선 그리기)는 두지 않는다.
constinit CVar<int32> VolumetricCloudSkyAoVar =
    cvar::Var("render.volumetric_cloud.sky_ao", 1)
        .Help("Render the cloud sky ambient occlusion map when the sky light enables cloud ambient "
              "occlusion (UE r.VolumetricCloud.SkyAO).")
        .Range(0, 1);

constinit CVar<float> VolumetricCloudSkyAoSnapLengthVar =
    cvar::Var("render.volumetric_cloud.sky_ao.snap_length", VolumetricCloudSkyAoDefaultSnapLength)
        .Help("Snapping size in kilometers of the cloud sky ambient occlusion map position (UE "
              "r.VolumetricCloud.SkyAO.SnapLength).")
        .Range(0.001f, 65504.0f);

constinit CVar<int32> VolumetricCloudSkyAoMaxResolutionVar =
    cvar::Var("render.volumetric_cloud.sky_ao.max_resolution",
              static_cast<int32>(VolumetricCloudSkyAoDefaultMaxResolution))
        .Help("Largest resolution of the cloud sky ambient occlusion map (UE "
              "r.VolumetricCloud.SkyAO.MaxResolution).")
        .Range(1, static_cast<int32>(VolumetricCloudShadowMapMaxResolutionLimit));

constinit CVar<int32> VolumetricCloudSkyAoTraceSampleCountVar =
    cvar::Var("render.volumetric_cloud.sky_ao.trace_sample_count",
              static_cast<int32>(VolumetricCloudSkyAoDefaultTraceSampleCount))
        .Help("Number of samples of each cloud sky ambient occlusion ray (UE "
              "r.VolumetricCloud.SkyAO.TraceSampleCount).")
        .Range(0, static_cast<int32>(VolumetricCloudSkyAoMaxTraceSampleCount));

constinit CVar<int32> VolumetricCloudSkyAoFilteringVar =
    cvar::Var("render.volumetric_cloud.sky_ao.filtering", 1)
        .Help("Gather the cloud sky ambient occlusion over a cone above each texel (UE "
              "r.VolumetricCloud.SkyAO.Filtering).")
        .Range(0, 1);

// whole-scene 그림자 캐시(Renderer 43.5c절 BW3a — UE r.Shadow.CacheWholeSceneShadows·
// r.Shadow.WholeSceneShadowCacheMb 기본값, ShadowSetup.cpp:125–157)다.
constinit CVar<int32> ShadowCacheWholeSceneVar =
    cvar::Var("render.shadow.cache_whole_scene", 1)
        .Help("Cache the static depth of point and spot light shadows "
              "(UE r.Shadow.CacheWholeSceneShadows).")
        .Range(0, 1);

constinit CVar<int32> ShadowWholeSceneCacheMbVar =
    cvar::Var("render.shadow.whole_scene_cache_mb", 150)
        .Help("Memory budget in MiB of cached shadow depths (UE r.Shadow.WholeSceneShadowCacheMb).")
        .Range(0, 4096);

// CSM 캐시(Renderer 43.5d절 BW3b — UE r.Shadow.CSMCaching 코드 기본 0, ShadowSetup.cpp:441–446)다.
constinit CVar<int32> ShadowCsmCachingVar =
    cvar::Var("render.shadow.csm_caching", 0)
        .Help("Cache the static depth of cascaded shadow map cascades while their projection stays "
              "the same (UE r.Shadow.CSMCaching; no scrolling).")
        .Range(0, 1);

// 실시간 sky light capture 시간 분할(Renderer 43.5e절 BW4 — UE
// r.SkyLight.RealTimeReflectionCapture.TimeSlice·.TimeSlice.SkyCloudCubeFacePerFrame 기본값,
// ReflectionEnvironmentRealTimeCapture.cpp:40–48)이다.
constinit CVar<int32> SkyLightTimeSliceVar =
    cvar::Var("render.sky_light.real_time_capture.time_slice", 1)
        .Help("Spread the real-time sky light capture and its filtering over several frames "
              "(UE r.SkyLight.RealTimeReflectionCapture.TimeSlice).")
        .Range(0, 1);

// 실시간 sky light capture 구름 해상도 나눔(Renderer 44.5f절 VC6d1 — UE
// r.SkyLight.RealTimeReflectionCapture.VolumetricCloudResolutionDivider 기본 2,
// ReflectionEnvironmentRealTimeCapture.cpp:65–68)이다.
constinit CVar<int32> SkyLightCloudResolutionDividerVar =
    cvar::Var("render.sky_light.real_time_capture.volumetric_cloud_resolution_divider",
              static_cast<int32>(VolumetricCloudSkyCaptureDefaultResolutionDivider))
        .Help(
            "Divider of the cube resolution the real-time sky light capture traces volumetric "
            "clouds at (UE r.SkyLight.RealTimeReflectionCapture.VolumetricCloudResolutionDivider).")
        .Range(1, static_cast<int32>(VolumetricCloudSkyCaptureMaxResolutionDivider));

// 실시간 sky light capture 불투명 그림자(Renderer 44.5f절 VC6d3 — UE
// r.SkyLight.RealTimeReflectionCapture.ShadowFromOpaque 기본 0,
// ReflectionEnvironmentRealTimeCapture.cpp:50–53)다.
constinit CVar<int32> SkyLightShadowFromOpaqueVar =
    cvar::Var("render.sky_light.real_time_capture.shadow_from_opaque", 0)
        .Help("Let volumetric clouds in the real-time sky light capture read the opaque shadow of "
              "the first atmospheric light from the main view (UE "
              "r.SkyLight.RealTimeReflectionCapture.ShadowFromOpaque).")
        .Range(0, 1);

constinit CVar<int32> SkyLightTimeSliceFacesVar =
    cvar::Var("render.sky_light.real_time_capture.faces_per_frame",
              static_cast<int32>(SkyLightTimeSliceDefaultFacesPerFrame))
        .Help("Cube faces the time-sliced real-time sky light capture renders per frame (UE "
              "r.SkyLight.RealTimeReflectionCapture.TimeSlice.SkyCloudCubeFacePerFrame).")
        .Range(1, 6);

// VoxelConeTracing(36.2절 — CRYENGINE SVOTI e_svoTI_* 기본을 cm로 옮김)다.
constinit CVar<int32> VoxelGiIntegrationModeVar =
    cvar::Var("render.voxel_gi.integration_mode", 0)
        .Help("Voxel cone tracing integration mode (CRYENGINE e_svoTI_IntegrationMode): 0 ambient "
              "occlusion and sky occlusion, 1 diffuse global illumination, 2 diffuse and specular.")
        .Range(0, 2);

constinit CVar<int32> VoxelGiBouncesVar =
    cvar::Var("render.voxel_gi.bounces", 1)
        .Help("Light bounces cached in the voxels (e_svoTI_NumberOfBounces).")
        .Range(0, 3);

constinit CVar<float> VoxelGiConeMaxLengthVar =
    cvar::Var("render.voxel_gi.cone_max_length", 1200.0f)
        .Help("Longest cone trace in cm (e_svoTI_ConeMaxLength 12 m).")
        .Range(100.0f, 10000.0f);

constinit CVar<float> VoxelGiMinVoxelSizeVar =
    cvar::Var("render.voxel_gi.min_voxel_size", 50.0f)
        .Help("Voxel size in cm of the nearest clipmap level (e_svoMinNodeSize 8 m / 16).")
        .Range(1.0f, 3200.0f);

constinit CVar<int32> VoxelGiLevelsVar =
    cvar::Var("render.voxel_gi.levels", 4)
        .Help("Clipmap levels around the camera; each level doubles the voxel size.")
        .Range(1, 8);

constinit CVar<int32> VoxelGiPagesPerAxisVar =
    cvar::Var("render.voxel_gi.pages_per_axis", 8)
        .Help("Brick pages per axis of every clipmap level (even).")
        .Range(2, 32);

constinit CVar<int32> VoxelGiBrickPoolVar =
    cvar::Var("render.voxel_gi.brick_pool", 128)
        .Help("Brick atlas resolution in voxels, 128 or 256 (e_svoVoxelPoolResolution).")
        .Range(128, 256);

constinit CVar<int32> VoxelGiBrickUpdatesVar =
    cvar::Var("render.voxel_gi.brick_updates_per_frame", 8)
        .Help("Bricks voxelized per frame (e_svoMaxBrickUpdates).")
        .Range(1, 1024);

constinit CVar<float> VoxelGiInjectionMultiplierVar =
    cvar::Var("render.voxel_gi.injection_multiplier", 1.0f)
        .Help("Direct light injected into the voxels (e_svoTI_InjectionMultiplier).")
        .Range(0.0f, 32.0f);

constinit CVar<float> VoxelGiEmissiveMultiplierVar =
    cvar::Var("render.voxel_gi.emissive_multiplier", 1.0f)
        .Help("Scale of the emissive light injected into the voxels; 1 lights the surroundings "
              "with the luminance that the material shows.")
        .Range(0.0f, 32.0f);

constinit CVar<float> VoxelGiSkyColorMultiplierVar =
    cvar::Var("render.voxel_gi.sky_color_multiplier", 1.0f)
        .Help("Sky light seen through the voxels (e_svoTI_SkyColorMultiplier).")
        .Range(0.0f, 32.0f);

constinit CVar<float> VoxelGiSpecularAmplifierVar =
    cvar::Var("render.voxel_gi.specular_amplifier", 1.0f)
        .Help("Specular voxel lighting scale (e_svoTI_SpecularAmplifier).")
        .Range(0.0f, 10.0f);

constinit CVar<float> VoxelGiDiffuseBiasVar =
    cvar::Var("render.voxel_gi.diffuse_bias", 0.05f)
        .Help("Constant ambient added to the diffuse voxel lighting (e_svoTI_DiffuseBias).")
        .Range(-4.0f, 4.0f);

constinit CVar<float> VoxelGiSsaoAmountVar =
    cvar::Var("render.voxel_gi.ssao_amount", 0.7f)
        .Help(
            "Screen space ambient occlusion kept while voxel lighting is on (e_svoTI_SSAOAmount).")
        .Range(0.0f, 1.0f);

constinit CVar<int32> VoxelGiTranslucencyVolumeVar =
    cvar::Var("render.voxel_gi.translucency_volume", 1)
        .Help("Voxel diffuse lighting of translucent surfaces through a froxel volume in "
              "integration modes 1 and 2 (UE r.Lumen.TranslucencyVolume.Enable).")
        .Range(0, 1);

constinit CVar<int32> VoxelGiTemporalFilterVar =
    cvar::Var("render.voxel_gi.temporal_filter", 1)
        .Help("Rotate the voxel cone kernel every frame and blend the screen voxel lighting with "
              "the reprojected history (CRYENGINE e_svoTI_TemporalFilteringBase).")
        .Range(0, 1);

// 반 해상도 화면 추적(Renderer 36.7.6절 VC8d)이다.
constinit CVar<int32> VoxelGiHalfResolutionVar =
    cvar::Var("render.voxel_gi.half_resolution", 1)
        .Help("Trace the screen voxel lighting at half width and height and upsample it with depth "
              "and normals (CRYENGINE e_svoTI_ResScaleBase 2); 0 traces every pixel.")
        .Range(0, 1);

// 시간 분할 재조명(Renderer 36.6b절 BW5b)이다. 0이면 바뀐 단계 전체를 그 프레임에 다시 주입한다.
constinit CVar<int32> VoxelGiRelightBudgetVar =
    cvar::Var("render.voxel_gi.relight_budget", 0)
        .Help("Voxel bricks of changed levels relit per frame in single-bounce voxel cone tracing; "
              "0 relights every changed level at once.")
        .Range(0, 4096);

// 6방향 radiance·opacity(Renderer 36.6d절 BW5d — C11 이방성 voxel)다. 끄면 무방향 표본만 쓴다.
constinit CVar<int32> VoxelGiDirectionalVar =
    cvar::Var("render.voxel_gi.directional", 0)
        .Help("Trace coarser voxel levels with six-direction radiance and opacity reduced from the "
              "finer level (anisotropic voxels, Crassin et al. 2011).")
        .Range(0, 1);

// voxel 전용 태양 그림자 맵(Renderer 36.6e절 BW5e — CE Sun RSM Inject)이다. 끄면 voxel 광선이다.
constinit CVar<int32> VoxelGiSunShadowMapVar =
    cvar::Var("render.voxel_gi.sun_shadow_map", 0)
        .Help("Inject the shadowing directional light into voxels through a voxel-only sun shadow "
              "map per clipmap level instead of voxel visibility rays.")
        .Range(0, 1);

// 지형 렌더 설정(Renderer 45.2.9절 TNR1b3 — 지형 3.8절 테이블)이다.
// 지형 최대 LOD 번호다(설정 범위 상한 — 공유 기하의 LOD 수 − 1).
constexpr int32 TerrainMaxForcedLodSetting = static_cast<int32>(TerrainMaxLodCount) - 1;

constinit CVar<int32> TerrainForcedLodVar =
    cvar::Var("terrain.forced_lod", -1)
        .Help(
            "Forced terrain LOD for every terrain component (UE render system ForcedLODOverride): "
            "-1 computes the LOD from the screen size, 0 or more forces that LOD clamped to the "
            "last LOD of each component.")
        .Range(-1, TerrainMaxForcedLodSetting);

constinit CVar<int32> TerrainAllowShadowsVar =
    cvar::Var("terrain.allow_shadows", 1)
        .Help("Terrain components cast shadows (UE r.AllowLandscapeShadows).")
        .Range(0, 1);

constinit CVar<int32> TerrainAsyncLodComputationVar =
    cvar::Var("terrain.async_lod_computation", 1)
        .Help("Split the per-view terrain LOD computation into worker ranges (UE "
              "r.LandscapeUseAsyncTasksForLODComputation).")
        .Range(0, 1);

constinit CVar<int32> TerrainRenderPolyteVar =
    cvar::Var("terrain.render_polyte", 1)
        .Help("Draw terrain regions that have a Polyte mesh with that mesh instead of the "
              "heightmap (UE landscape.RenderNanite).")
        .Range(0, 1);

} // namespace renderer_settings_detail

Result<void> RegisterRendererSettings(config::ConfigContext& context) noexcept {
    // 지형 설정은 영역 terrain이다(지형 3.8절 — 기본 영역 테이블에 없다. 지형 모듈 설정이 먼저
    // 더했으면 그대로 쓴다).
    if (auto region = context.RegisterConsoleRegion("terrain");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.Register(renderer_settings_detail::GpuSceneMaxInstancesVar);
        !registered) {
        return registered;
    }

    if (auto registered = RegisterDepthOfFieldCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterMotionBlurCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterCustomDepthCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterTextureStreamingCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterReflectionMixingCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterPostMaterialCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterLensCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterAntiAliasingCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterBloomCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterColorCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterDisplayOutputCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterFrameGenerationCVars(context); !registered) {
        return registered;
    }

    if (auto registered = RegisterRendererSystemCVars(context); !registered) {
        return registered;
    }

    return context.Register(
        renderer_settings_detail::DepthPrepassVar, renderer_settings_detail::DBufferDecalsVar,
        renderer_settings_detail::LayeredSurfaceStorageVar,
        renderer_settings_detail::ToonProfileResolutionVar,
        renderer_settings_detail::SpecularProfileResolutionVar,
        renderer_settings_detail::ToonUnifiedDiffuseVar,
        renderer_settings_detail::ToonReflectionQuantizationVar,
        renderer_settings_detail::SupportPrimitiveAlphaHoldoutVar,
        renderer_settings_detail::MsaaCountVar, renderer_settings_detail::RenderPathVar,
        renderer_settings_detail::ScreenPercentageVar,
        renderer_settings_detail::TemporalUpsamplingVar,
        renderer_settings_detail::TemporalUpscalerVar, renderer_settings_detail::UpscalerQualityVar,
        renderer_settings_detail::FsrSharpnessVar, renderer_settings_detail::DlssModelVar,
        renderer_settings_detail::PropagateAlphaVar,
        renderer_settings_detail::QuantizationDitherBitsVar,
        renderer_settings_detail::SubsurfaceTransmittanceDistanceVar,
        renderer_settings_detail::SubsurfaceEnableVar, renderer_settings_detail::SubsurfaceScaleVar,
        renderer_settings_detail::PreExposureOverrideVar,
        renderer_settings_detail::ApplyLocalExposureToBloomVar,
        renderer_settings_detail::PostProcessingResolutionVar,
        renderer_settings_detail::PostDownsampleQualityVar,
        renderer_settings_detail::PostDownsampleChainQualityVar,
        renderer_settings_detail::ExposureFusionTargetLuminanceVar,
        renderer_settings_detail::ExposureFusionLevelsVar,
        renderer_settings_detail::LocalExposureVisualizationModeVar,
        renderer_settings_detail::EyeAdaptationVisualizeDebugTypeVar,
        renderer_settings_detail::EyeAdaptationVisualizeLuminanceScaleVar,
        renderer_settings_detail::EyeAdaptationMethodOverrideVar,
        renderer_settings_detail::EyeAdaptationQualityVar,
        renderer_settings_detail::EyeAdaptationLensAttenuationVar,
        renderer_settings_detail::EyeAdaptationBlackHistogramBucketInfluenceVar,
        renderer_settings_detail::EyeAdaptationExponentialTransitionDistanceVar,
        renderer_settings_detail::AutoExposureExtendLuminanceRangeVar,
        renderer_settings_detail::AutoExposureLuminanceMethodVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsReconstructVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsPositionBiasVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsLuminanceScaleVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsMinBaseColorLuminanceVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsPrecalculatedVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsDownscaleFactorVar,
        renderer_settings_detail::AutoExposureIgnoreMaterialsDebugVar,
        renderer_settings_detail::EyeAdaptationCurveLutVar,
        renderer_settings_detail::EyeAdaptationCurveLutSamplesVar,
        renderer_settings_detail::EyeAdaptationCurveLutMinXVar,
        renderer_settings_detail::EyeAdaptationCurveLutMaxXVar,
        renderer_settings_detail::SubsurfaceHalfResVar,
        renderer_settings_detail::SubsurfaceSubpixelThresholdVar,
        renderer_settings_detail::SubsurfaceSampleSetVar,
        renderer_settings_detail::SubsurfaceFilterVar,
        renderer_settings_detail::SubsurfaceSamplingChannelVar,
        renderer_settings_detail::SubsurfaceHalfResForceSeparableVar,
        renderer_settings_detail::SubsurfaceBurleyQualityVar,
        renderer_settings_detail::SubsurfaceBurleyNumSamplesOverrideVar,
        renderer_settings_detail::SubsurfaceBurleyMinMipsTileCountVar,
        renderer_settings_detail::SubsurfaceBurleyProfileIdCacheVar,
        renderer_settings_detail::SubsurfaceBurleyBilateralFilterVar,
        renderer_settings_detail::TranslucencyStandardSeparatedVar,
        renderer_settings_detail::TranslucencySeparateVar,
        renderer_settings_detail::TranslucencyAutoBeforeDepthOfFieldVar,
        renderer_settings_detail::MaxAnisotropyVar, renderer_settings_detail::TextureQualityGroup,
        renderer_settings_detail::LightGridPixelSizeVar,
        renderer_settings_detail::LightGridSizeZVar,
        renderer_settings_detail::LightGridMaxLightsPerCellVar,
        renderer_settings_detail::LightCullingMaxDistanceVar,
        renderer_settings_detail::ContactShadowsVar,
        renderer_settings_detail::VoxelGiIntegrationModeVar,
        renderer_settings_detail::VoxelGiBouncesVar,
        renderer_settings_detail::VoxelGiConeMaxLengthVar,
        renderer_settings_detail::VoxelGiMinVoxelSizeVar,
        renderer_settings_detail::VoxelGiLevelsVar,
        renderer_settings_detail::VoxelGiPagesPerAxisVar,
        renderer_settings_detail::VoxelGiBrickPoolVar,
        renderer_settings_detail::VoxelGiBrickUpdatesVar,
        renderer_settings_detail::VoxelGiInjectionMultiplierVar,
        renderer_settings_detail::VoxelGiEmissiveMultiplierVar,
        renderer_settings_detail::VoxelGiSkyColorMultiplierVar,
        renderer_settings_detail::VoxelGiSpecularAmplifierVar,
        renderer_settings_detail::VoxelGiDiffuseBiasVar,
        renderer_settings_detail::VoxelGiSsaoAmountVar,
        renderer_settings_detail::VoxelGiTranslucencyVolumeVar,
        renderer_settings_detail::VoxelGiTemporalFilterVar,
        renderer_settings_detail::VoxelGiHalfResolutionVar,
        renderer_settings_detail::VoxelGiRelightBudgetVar,
        renderer_settings_detail::VoxelGiDirectionalVar,
        renderer_settings_detail::VoxelGiSunShadowMapVar,
        renderer_settings_detail::VolumetricFogVar,
        renderer_settings_detail::VolumetricFogGridPixelSizeVar,
        renderer_settings_detail::VolumetricFogGridSizeZVar,
        renderer_settings_detail::VolumetricFogDepthDistributionScaleVar,
        renderer_settings_detail::VolumetricFogTemporalReprojectionVar,
        renderer_settings_detail::VolumetricFogJitterVar,
        renderer_settings_detail::VolumetricFogHistoryWeightVar,
        renderer_settings_detail::VolumetricFogHistoryMissSupersampleCountVar,
        renderer_settings_detail::VolumetricFogInverseSquaredLightDistanceBiasScaleVar,
        renderer_settings_detail::VolumetricFogEmissiveVar,
        renderer_settings_detail::VolumetricFogConservativeDepthVar,
        renderer_settings_detail::VolumetricFogGridCenterOffsetFromDepthVar,
        renderer_settings_detail::VolumetricFogOffsetThresholdToAcceptDepthOffsetVar,
        renderer_settings_detail::VolumetricFogFilteringQualityVar,
        renderer_settings_detail::LocalFogVolumeVar,
        renderer_settings_detail::LocalFogVolumeGlobalStartDistanceVar,
        renderer_settings_detail::LocalFogVolumeTilePixelSizeVar,
        renderer_settings_detail::LocalFogVolumeTileMaxInstanceCountVar,
        renderer_settings_detail::LocalFogVolumeRenderIntoVolumetricFogVar,
        renderer_settings_detail::LocalFogVolumeMaxDensityIntoVolumetricFogVar,
        renderer_settings_detail::LightShaftQualityVar,
        renderer_settings_detail::LightShaftAllowTaaVar,
        renderer_settings_detail::LightShaftDownsampleFactorVar,
        renderer_settings_detail::LightShaftBlurPassesVar,
        renderer_settings_detail::LightShaftFirstPassDistanceVar,
        renderer_settings_detail::TranslucencyLightingVolumeVar,
        renderer_settings_detail::TranslucencyLightingVolumeDimVar,
        renderer_settings_detail::TranslucencyLightingVolumeInnerDistanceVar,
        renderer_settings_detail::TranslucencyLightingVolumeOuterDistanceVar,
        renderer_settings_detail::TranslucencyLightingVolumeMinFovVar,
        renderer_settings_detail::TranslucencyLightingVolumeFovSnapFactorVar,
        renderer_settings_detail::TranslucencyLightingVolumeAdaptToPerspectiveVar,
        renderer_settings_detail::TranslucencyLightingVolumeFreezePositionVar,
        renderer_settings_detail::TranslucencyLightingVolumePositionOffsetRadiusVar,
        renderer_settings_detail::TranslucencyLightingVolumeBatchVar,
        renderer_settings_detail::TranslucencyLightingVolumeAccurateRectLightsVar,
        renderer_settings_detail::TranslucencyLightingVolumeInjectDirectionalLightCsmVar,
        renderer_settings_detail::TranslucencyLightingVolumeBlurVar,
        renderer_settings_detail::TranslucencyLightingVolumeTemporalVar,
        renderer_settings_detail::TranslucencyLightingVolumeHistoryWeightVar,
        renderer_settings_detail::TranslucencyLightingVolumeMarkVoxelsVar,
        renderer_settings_detail::TranslucencyLightingVolumeVisualizeVar,
        renderer_settings_detail::TranslucencyLightingVolumeVisualizeRadiusScaleVar,
        renderer_settings_detail::TranslucencyLightingVolumeVisualizeCascadeIndexVar,
        renderer_settings_detail::TranslucencyLightingVolumeDebugVar,
        renderer_settings_detail::DebugPrintFontSizeVar,
        renderer_settings_detail::DebugPrintFontSpacingXVar,
        renderer_settings_detail::DebugPrintFontSpacingYVar,
        renderer_settings_detail::DebugPrintMaxCharactersVar,
        renderer_settings_detail::DebugPrintMaxLinesVar,
        renderer_settings_detail::DebugPrintMaxTrianglesVar,
        renderer_settings_detail::DebugPrintDrawOccludedLinesVar,
        renderer_settings_detail::VolumetricCloudVar,
        renderer_settings_detail::VolumetricCloudDistanceToSampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudSampleMinCountVar,
        renderer_settings_detail::VolumetricCloudSampleClampCountVar,
        renderer_settings_detail::VolumetricCloudViewRaySampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudNearSampleSpacingVar,
        renderer_settings_detail::VolumetricCloudReflectionRaySampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudStepSizeOnZeroConservativeDensityVar,
        renderer_settings_detail::VolumetricCloudShadowViewRaySampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudShadowOccludedSampleReductionVar,
        renderer_settings_detail::VolumetricCloudShadowReflectionRaySampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudDistantSkyLightSamplingVar,
        renderer_settings_detail::VolumetricCloudAerialPerspectiveSamplingVar,
        renderer_settings_detail::VolumetricCloudApplyFogLateVar,
        renderer_settings_detail::VolumetricCloudApplyFogOnAllPixelVar,
        renderer_settings_detail::VolumetricCloudSoftBlendingDistanceOnTranslucentVar,
        renderer_settings_detail::VolumetricCloudApplyFogLateCloudOnTranslucentVar,
        renderer_settings_detail::VolumetricCloudAtmosphericLightsSamplingVar,
        renderer_settings_detail::VolumetricCloudSampleAtmosphericLightShadowmapVar,
        renderer_settings_detail::SkyAtmosphereSampleLightShadowmapVar,
        renderer_settings_detail::SupportCloudShadowOnForwardLitTranslucentVar,
        renderer_settings_detail::SingleLayerWaterSupportCloudShadowVar,
        renderer_settings_detail::VolumetricRenderTargetModeVar,
        renderer_settings_detail::VolumetricRenderTargetMinDistanceKmToEnableReprojectionVar,
        renderer_settings_detail::VolumetricRenderTargetReprojectionBoxConstraintVar,
        renderer_settings_detail::VolumetricRenderTargetMinDistanceKmToDisableDisocclusionVar,
        renderer_settings_detail::VolumetricRenderTargetScaleVar,
        renderer_settings_detail::VolumetricCloudShadowMapVar,
        renderer_settings_detail::VolumetricCloudShadowMapSnapLengthVar,
        renderer_settings_detail::VolumetricCloudShadowMapSnapToPixelGridVar,
        renderer_settings_detail::VolumetricCloudShadowMapRaySampleMaxCountVar,
        renderer_settings_detail::VolumetricCloudShadowMapLightDistanceOverrideVar,
        renderer_settings_detail::VolumetricCloudShadowMapRaySampleHorizonMultiplierVar,
        renderer_settings_detail::VolumetricCloudShadowMapMaxResolutionVar,
        renderer_settings_detail::VolumetricCloudShadowMapSpatialFilteringVar,
        renderer_settings_detail::VolumetricCloudShadowMapTemporalNewFrameWeightVar,
        renderer_settings_detail::VolumetricCloudSkyAoVar,
        renderer_settings_detail::VolumetricCloudSkyAoSnapLengthVar,
        renderer_settings_detail::VolumetricCloudSkyAoMaxResolutionVar,
        renderer_settings_detail::VolumetricCloudSkyAoTraceSampleCountVar,
        renderer_settings_detail::VolumetricCloudSkyAoFilteringVar,
        renderer_settings_detail::ShadowCacheWholeSceneVar,
        renderer_settings_detail::ShadowWholeSceneCacheMbVar,
        renderer_settings_detail::ShadowCsmCachingVar,
        renderer_settings_detail::SkyLightTimeSliceVar,
        renderer_settings_detail::SkyLightTimeSliceFacesVar,
        renderer_settings_detail::SkyLightCloudResolutionDividerVar,
        renderer_settings_detail::SkyLightShadowFromOpaqueVar,
        renderer_settings_detail::VolumetricCloudHighQualityAerialPerspectiveVar,
        renderer_settings_detail::VolumetricCloudDisableComputeVar,
        renderer_settings_detail::VolumetricCloudEmptySpaceSkippingVar,
        renderer_settings_detail::VolumetricCloudEmptySpaceSkippingVolumeDepthVar,
        renderer_settings_detail::VolumetricCloudEmptySpaceSkippingStartTracingSliceBiasVar,
        renderer_settings_detail::VolumetricCloudEmptySpaceSkippingSampleCornersVar,
        renderer_settings_detail::VolumetricCloudEnableLocalLightsSamplingVar,
        renderer_settings_detail::VolumetricCloudLocalLightsShadowSampleCountVar,
        renderer_settings_detail::HeterogeneousVolumesVar,
        renderer_settings_detail::HeterogeneousVolumesAllowedVar,
        renderer_settings_detail::HeterogeneousVolumesMaxStepCountVar,
        renderer_settings_detail::HeterogeneousVolumesStepSizeVar,
        renderer_settings_detail::HeterogeneousVolumesShadowStepSizeVar,
        renderer_settings_detail::HeterogeneousVolumesMaxTraceDistanceVar,
        renderer_settings_detail::HeterogeneousVolumesMaxShadowTraceDistanceVar,
        renderer_settings_detail::HeterogeneousVolumesJitterVar,
        renderer_settings_detail::HeterogeneousVolumesLightTypeDirectionalVar,
        renderer_settings_detail::HeterogeneousVolumesLightTypePointVar,
        renderer_settings_detail::HeterogeneousVolumesLightTypeSpotVar,
        renderer_settings_detail::HeterogeneousVolumesLightTypeRectVar,
        renderer_settings_detail::HeterogeneousVolumesScalabilityVar,
        renderer_settings_detail::HeterogeneousVolumesLightingCacheVar,
        renderer_settings_detail::HeterogeneousVolumesLightingCacheDownsampleFactorVar,
        renderer_settings_detail::HeterogeneousVolumesLightingCacheBoundsCullingVar,
        renderer_settings_detail::HeterogeneousVolumesHeightFogVar,
        renderer_settings_detail::HeterogeneousVolumesVolumetricFogVar,
        renderer_settings_detail::HeterogeneousVolumesApplyFogInscatteringVar,
        renderer_settings_detail::HeterogeneousVolumesDepthSortVar,
        renderer_settings_detail::HeterogeneousVolumesClodVar,
        renderer_settings_detail::HeterogeneousVolumesClodBiasVar,
        renderer_settings_detail::HeterogeneousVolumesDownsampleFactorVar,
        renderer_settings_detail::HeterogeneousVolumesUpsampleVar,
        renderer_settings_detail::HeterogeneousVolumesFilterVar,
        renderer_settings_detail::HeterogeneousVolumesFilterWidthVar,
        renderer_settings_detail::HeterogeneousVolumesVelocityVar,
        renderer_settings_detail::HeterogeneousVolumesStochasticFilteringVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsTypeVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsResolutionVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsPrecisionVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsNearClippingDistanceVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsCascadesVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsCascadesPixelSnappingVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsLightTypeDirectionalVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsLightTypePointVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsLightTypeSpotVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsLightTypeRectVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsMaxSampleCountVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsAbsoluteErrorThresholdVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsRelativeErrorThresholdVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsUseAvsmCompressionVar,
        renderer_settings_detail::HeterogeneousVolumesLightingCacheUseAvsmVar,
        renderer_settings_detail::TranslucencyHeterogeneousVolumesVar,
        renderer_settings_detail::TranslucencyHeterogeneousVolumesTypeVar,
        renderer_settings_detail::HeterogeneousVolumesCompositionVar,
        renderer_settings_detail::HeterogeneousVolumesRefractionUseAvsmVar,
        renderer_settings_detail::HeterogeneousVolumesRefractionTransmittanceThresholdVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsCameraDownsampleFactorVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsUseCameraSceneDepthVar,
        renderer_settings_detail::HeterogeneousVolumesSupportOverlappingVolumesVar,
        renderer_settings_detail::HeterogeneousVolumesPreshadingVar,
        renderer_settings_detail::HeterogeneousVolumesPreshadingClodVar,
        renderer_settings_detail::HeterogeneousVolumesPreshadingPixelFormatVar,
        renderer_settings_detail::HeterogeneousVolumesVolumeResolutionXVar,
        renderer_settings_detail::HeterogeneousVolumesVolumeResolutionYVar,
        renderer_settings_detail::HeterogeneousVolumesVolumeResolutionZVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsPipelineVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsStepSizeVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsShadingRateVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsOutOfFrustumShadingRateVar,
        renderer_settings_detail::HeterogeneousVolumesShadowsJitterVar,
        renderer_settings_detail::HeterogeneousVolumesOrthoGridVar,
        renderer_settings_detail::HeterogeneousVolumesOrthoGridMaxBottomLevelMemoryVar,
        renderer_settings_detail::HeterogeneousVolumesBottomLevelGridResolutionVar,
        renderer_settings_detail::HeterogeneousVolumesHomogeneousAggregationVar,
        renderer_settings_detail::HeterogeneousVolumesHomogeneousAggregationThresholdVar,
        renderer_settings_detail::HeterogeneousVolumesIndirectionGridVar,
        renderer_settings_detail::HeterogeneousVolumesIndirectionGridResolutionVar,
        renderer_settings_detail::HeterogeneousVolumesMinimumVoxelSizeInFrustumVar,
        renderer_settings_detail::HeterogeneousVolumesMinimumVoxelSizeOutsideFrustumVar,
        renderer_settings_detail::HeterogeneousVolumesMajorantGridVar,
        renderer_settings_detail::HeterogeneousVolumesMajorantGridMaxVar,
        renderer_settings_detail::HeterogeneousVolumesDebugVar,
        renderer_settings_detail::HeterogeneousVolumesIndirectLightingVar,
        renderer_settings_detail::HeterogeneousVolumesIndirectLightingModeVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionDownsampleFactorVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionRayCountXVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionRayCountYVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionMaxTraceDistanceVar,
        renderer_settings_detail::HeterogeneousVolumesAmbientOcclusionMaxStepCountVar,
        renderer_settings_detail::SparseVolumeTextureVar,
        renderer_settings_detail::SvtStreamingForceBlockingRequestsVar,
        renderer_settings_detail::SvtStreamingEmptyPhysicalTileTexturesVar,
        renderer_settings_detail::SvtStreamingMaxPendingRequestsVar,
        renderer_settings_detail::SvtStreamingRequestSizeVar,
        renderer_settings_detail::SvtStreamingBandwidthLimitVar,
        renderer_settings_detail::SvtStreamingInstanceCleanupThresholdVar,
        renderer_settings_detail::SvtStreamingInstanceWindowSizeVar,
        renderer_settings_detail::SvtStreamingForceEstimateFrameRateVar,
        renderer_settings_detail::SvtStreamingRequestSizeGranularityVar,
        renderer_settings_detail::TerrainForcedLodVar,
        renderer_settings_detail::TerrainAllowShadowsVar,
        renderer_settings_detail::TerrainAsyncLodComputationVar,
        renderer_settings_detail::TerrainRenderPolyteVar);
}

ShadowCacheSettings ShadowCacheSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    ShadowCacheSettings settings;
    settings.cacheWholeScene = ShadowCacheWholeSceneVar.Get() != 0;
    settings.wholeSceneCacheMb = static_cast<uint32>(ShadowWholeSceneCacheMbVar.Get());
    settings.csmCaching = ShadowCsmCachingVar.Get() != 0;
    return settings;
}

TerrainRenderSettings TerrainRenderSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    TerrainRenderSettings settings;
    settings.forcedLod = TerrainForcedLodVar.Get();
    settings.allowShadows = TerrainAllowShadowsVar.Get() != 0;
    settings.asyncLodComputation = TerrainAsyncLodComputationVar.Get() != 0;
    settings.renderPolyte = TerrainRenderPolyteVar.Get() != 0;
    return settings;
}

SkyLightTimeSliceSettings SkyLightTimeSliceSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    SkyLightTimeSliceSettings settings;
    settings.enabled = SkyLightTimeSliceVar.Get() != 0;
    settings.facesPerFrame = static_cast<uint32>(SkyLightTimeSliceFacesVar.Get());
    return settings;
}

VolumetricFogSettings VolumetricFogSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    VolumetricFogSettings settings;
    settings.enabled = VolumetricFogVar.Get() != 0;
    settings.gridPixelSize = static_cast<uint32>(VolumetricFogGridPixelSizeVar.Get());
    settings.gridSizeZ = static_cast<uint32>(VolumetricFogGridSizeZVar.Get());
    settings.depthDistributionScale = VolumetricFogDepthDistributionScaleVar.Get();
    settings.temporalReprojection = VolumetricFogTemporalReprojectionVar.Get() != 0;
    settings.jitter = VolumetricFogJitterVar.Get() != 0;
    settings.historyWeight = VolumetricFogHistoryWeightVar.Get();
    settings.historyMissSupersampleCount = SnapVolumetricFogSupersampleCount(
        static_cast<uint32>(VolumetricFogHistoryMissSupersampleCountVar.Get()));
    settings.inverseSquaredLightDistanceBiasScale =
        VolumetricFogInverseSquaredLightDistanceBiasScaleVar.Get();
    settings.emissive = VolumetricFogEmissiveVar.Get() != 0;
    settings.conservativeDepth = VolumetricFogConservativeDepthVar.Get() != 0;
    settings.gridCenterOffsetFromDepth = VolumetricFogGridCenterOffsetFromDepthVar.Get();
    settings.offsetThresholdToAcceptDepthOffset =
        VolumetricFogOffsetThresholdToAcceptDepthOffsetVar.Get();
    settings.filteringQuality = static_cast<uint32>(VolumetricFogFilteringQualityVar.Get());
    return settings;
}

HeterogeneousVolumeSettings HeterogeneousVolumeSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    HeterogeneousVolumeSettings settings;
    settings.enabled =
        HeterogeneousVolumesVar.Get() != 0 && HeterogeneousVolumesAllowedVar.Get() != 0;
    settings.maxStepCount = HeterogeneousVolumesMaxStepCountVar.Get();
    settings.stepSize = HeterogeneousVolumesStepSizeVar.Get();
    settings.shadowStepSize = HeterogeneousVolumesShadowStepSizeVar.Get();
    settings.maxTraceDistance = HeterogeneousVolumesMaxTraceDistanceVar.Get();
    settings.maxShadowTraceDistance = HeterogeneousVolumesMaxShadowTraceDistanceVar.Get();
    settings.jitter = HeterogeneousVolumesJitterVar.Get() != 0;
    settings.lightTypeDirectional = HeterogeneousVolumesLightTypeDirectionalVar.Get() != 0;
    settings.lightTypePoint = HeterogeneousVolumesLightTypePointVar.Get() != 0;
    settings.lightTypeSpot = HeterogeneousVolumesLightTypeSpotVar.Get() != 0;
    settings.lightTypeRect = HeterogeneousVolumesLightTypeRectVar.Get() != 0;
    settings.scalability = HeterogeneousVolumesScalabilityVar.Get();
    settings.lightingCacheMode = HeterogeneousVolumesLightingCacheVar.Get();
    settings.lightingCacheDownsampleFactor =
        HeterogeneousVolumesLightingCacheDownsampleFactorVar.Get();
    settings.lightingCacheBoundsCulling =
        HeterogeneousVolumesLightingCacheBoundsCullingVar.Get() != 0;
    settings.heightFog = HeterogeneousVolumesHeightFogVar.Get() != 0;
    settings.volumetricFog = HeterogeneousVolumesVolumetricFogVar.Get() != 0;
    settings.fogInscatteringMode = HeterogeneousVolumesApplyFogInscatteringVar.Get();
    settings.depthSort = HeterogeneousVolumesDepthSortVar.Get() != 0;
    settings.continuousLod = HeterogeneousVolumesClodVar.Get() != 0;
    settings.continuousLodBias = HeterogeneousVolumesClodBiasVar.Get();
    settings.downsampleFactor = HeterogeneousVolumesDownsampleFactorVar.Get();
    settings.upsampleMode = HeterogeneousVolumesUpsampleVar.Get();
    settings.filterMode = HeterogeneousVolumesFilterVar.Get();
    settings.filterWidth = HeterogeneousVolumesFilterWidthVar.Get();
    settings.velocity = HeterogeneousVolumesVelocityVar.Get() != 0;
    settings.stochasticFiltering = HeterogeneousVolumesStochasticFilteringVar.Get();
    settings.shadows = HeterogeneousVolumesShadowsVar.Get() != 0;
    settings.shadowType = HeterogeneousVolumesShadowsTypeVar.Get();
    settings.shadowResolution = HeterogeneousVolumesShadowsResolutionVar.Get();
    settings.shadowPrecision = HeterogeneousVolumesShadowsPrecisionVar.Get();
    settings.shadowNearClippingDistance = HeterogeneousVolumesShadowsNearClippingDistanceVar.Get();
    settings.shadowCascades = HeterogeneousVolumesShadowsCascadesVar.Get();
    settings.shadowCascadePixelSnapping = HeterogeneousVolumesShadowsCascadesPixelSnappingVar.Get();
    settings.shadowLightTypeDirectional =
        HeterogeneousVolumesShadowsLightTypeDirectionalVar.Get() != 0;
    settings.shadowLightTypePoint = HeterogeneousVolumesShadowsLightTypePointVar.Get() != 0;
    settings.shadowLightTypeSpot = HeterogeneousVolumesShadowsLightTypeSpotVar.Get() != 0;
    settings.shadowLightTypeRect = HeterogeneousVolumesShadowsLightTypeRectVar.Get() != 0;
    settings.shadowMaxSampleCount = HeterogeneousVolumesShadowsMaxSampleCountVar.Get();
    settings.shadowAbsoluteErrorThreshold =
        HeterogeneousVolumesShadowsAbsoluteErrorThresholdVar.Get();
    settings.shadowRelativeErrorThreshold =
        HeterogeneousVolumesShadowsRelativeErrorThresholdVar.Get();
    settings.shadowUseAvsmCompression = HeterogeneousVolumesShadowsUseAvsmCompressionVar.Get() != 0;
    settings.lightingCacheUseAvsm = HeterogeneousVolumesLightingCacheUseAvsmVar.Get() != 0;
    settings.translucencyComposite = TranslucencyHeterogeneousVolumesVar.Get() != 0;
    settings.translucencyType = TranslucencyHeterogeneousVolumesTypeVar.Get();
    settings.composition = HeterogeneousVolumesCompositionVar.Get();
    settings.refractionUseAvsm = HeterogeneousVolumesRefractionUseAvsmVar.Get() != 0;
    settings.refractionTransmittanceThreshold =
        HeterogeneousVolumesRefractionTransmittanceThresholdVar.Get();
    settings.shadowCameraDownsampleFactor =
        HeterogeneousVolumesShadowsCameraDownsampleFactorVar.Get();
    settings.shadowUseCameraSceneDepth =
        HeterogeneousVolumesShadowsUseCameraSceneDepthVar.Get() != 0;
    settings.supportOverlappingVolumes =
        HeterogeneousVolumesSupportOverlappingVolumesVar.Get() != 0;
    settings.preshading = HeterogeneousVolumesPreshadingVar.Get() != 0;
    settings.preshadingClod = HeterogeneousVolumesPreshadingClodVar.Get();
    settings.preshadingPixelFormat = HeterogeneousVolumesPreshadingPixelFormatVar.Get();
    settings.volumeResolutionOverride = IntVec3(HeterogeneousVolumesVolumeResolutionXVar.Get(),
                                                HeterogeneousVolumesVolumeResolutionYVar.Get(),
                                                HeterogeneousVolumesVolumeResolutionZVar.Get());
    settings.shadowPipeline = HeterogeneousVolumesShadowsPipelineVar.Get();
    settings.shadowGridStepSize = HeterogeneousVolumesShadowsStepSizeVar.Get();
    settings.shadowShadingRate = HeterogeneousVolumesShadowsShadingRateVar.Get();
    settings.shadowOutOfFrustumShadingRate =
        HeterogeneousVolumesShadowsOutOfFrustumShadingRateVar.Get();
    settings.shadowGridJitter = HeterogeneousVolumesShadowsJitterVar.Get() != 0;
    settings.orthoGrid = HeterogeneousVolumesOrthoGridVar.Get() != 0;
    settings.orthoGridMaxBottomLevelMemoryMb =
        HeterogeneousVolumesOrthoGridMaxBottomLevelMemoryVar.Get();
    settings.gridBottomLevelResolution = HeterogeneousVolumesBottomLevelGridResolutionVar.Get();
    settings.gridHomogeneousAggregation = HeterogeneousVolumesHomogeneousAggregationVar.Get() != 0;
    settings.gridHomogeneousThreshold =
        HeterogeneousVolumesHomogeneousAggregationThresholdVar.Get();
    settings.gridIndirection = HeterogeneousVolumesIndirectionGridVar.Get() != 0;
    settings.gridIndirectionResolution = HeterogeneousVolumesIndirectionGridResolutionVar.Get();
    settings.gridMinVoxelSizeInFrustum = HeterogeneousVolumesMinimumVoxelSizeInFrustumVar.Get();
    settings.gridMinVoxelSizeOutsideFrustum =
        HeterogeneousVolumesMinimumVoxelSizeOutsideFrustumVar.Get();
    settings.gridMajorant = HeterogeneousVolumesMajorantGridVar.Get() != 0;
    settings.gridMajorantMax = HeterogeneousVolumesMajorantGridMaxVar.Get() != 0;
    settings.debug = HeterogeneousVolumesDebugVar.Get();
    settings.indirectLighting = HeterogeneousVolumesIndirectLightingVar.Get();
    settings.indirectLightingMode = HeterogeneousVolumesIndirectLightingModeVar.Get();
    settings.ambientOcclusion = HeterogeneousVolumesAmbientOcclusionVar.Get() != 0;
    settings.ambientOcclusionDownsampleFactor =
        HeterogeneousVolumesAmbientOcclusionDownsampleFactorVar.Get();
    settings.ambientOcclusionRayCountX = HeterogeneousVolumesAmbientOcclusionRayCountXVar.Get();
    settings.ambientOcclusionRayCountY = HeterogeneousVolumesAmbientOcclusionRayCountYVar.Get();
    settings.ambientOcclusionMaxTraceDistance =
        HeterogeneousVolumesAmbientOcclusionMaxTraceDistanceVar.Get();
    settings.ambientOcclusionMaxStepCount =
        HeterogeneousVolumesAmbientOcclusionMaxStepCountVar.Get();
    return settings;
}

LocalFogVolumeSettings LocalFogVolumeSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    LocalFogVolumeSettings settings;
    settings.enabled = LocalFogVolumeVar.Get() != 0;
    settings.globalStartDistance = LocalFogVolumeGlobalStartDistanceVar.Get();
    settings.tilePixelSize = static_cast<uint32>(LocalFogVolumeTilePixelSizeVar.Get());
    settings.tileMaxInstanceCount =
        static_cast<uint32>(LocalFogVolumeTileMaxInstanceCountVar.Get());
    settings.renderIntoVolumetricFog = LocalFogVolumeRenderIntoVolumetricFogVar.Get() != 0;
    settings.maxDensityIntoVolumetricFog = LocalFogVolumeMaxDensityIntoVolumetricFogVar.Get();
    return settings;
}

LightShaftSettings LightShaftSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    LightShaftSettings settings;
    settings.enabled = LightShaftQualityVar.Get() != 0;
    settings.allowTemporalAntiAliasing = LightShaftAllowTaaVar.Get() != 0;
    settings.downsampleFactor = static_cast<uint32>(LightShaftDownsampleFactorVar.Get());
    settings.blurPasses = static_cast<uint32>(LightShaftBlurPassesVar.Get());
    settings.firstPassDistance = LightShaftFirstPassDistanceVar.Get();
    return settings;
}

TranslucencyLightingVolumeSettings TranslucencyLightingVolumeSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    TranslucencyLightingVolumeSettings settings;
    settings.enabled = TranslucencyLightingVolumeVar.Get() != 0;
    settings.dim = TranslucencyLightingVolumeDimVar.Get();
    settings.innerDistance = TranslucencyLightingVolumeInnerDistanceVar.Get();
    settings.outerDistance = TranslucencyLightingVolumeOuterDistanceVar.Get();
    settings.minFov = TranslucencyLightingVolumeMinFovVar.Get();
    settings.fovSnapFactor = TranslucencyLightingVolumeFovSnapFactorVar.Get();
    settings.adaptToPerspective = TranslucencyLightingVolumeAdaptToPerspectiveVar.Get() != 0;
    settings.freezePosition = TranslucencyLightingVolumeFreezePositionVar.Get() != 0;
    settings.positionOffsetRadius = TranslucencyLightingVolumePositionOffsetRadiusVar.Get();
    settings.batch = TranslucencyLightingVolumeBatchVar.Get() != 0;
    settings.accurateRectLights = TranslucencyLightingVolumeAccurateRectLightsVar.Get() != 0;
    settings.injectDirectionalLightCsm =
        TranslucencyLightingVolumeInjectDirectionalLightCsmVar.Get() != 0;
    settings.blur = TranslucencyLightingVolumeBlurVar.Get() != 0;
    settings.temporal = TranslucencyLightingVolumeTemporalVar.Get() != 0;
    settings.historyWeight = TranslucencyLightingVolumeHistoryWeightVar.Get();
    settings.markVoxels = TranslucencyLightingVolumeMarkVoxelsVar.Get() != 0;
    settings.visualize = TranslucencyLightingVolumeVisualizeVar.Get() != 0;
    settings.visualizeRadiusScale = TranslucencyLightingVolumeVisualizeRadiusScaleVar.Get();
    settings.visualizeCascadeIndex = TranslucencyLightingVolumeVisualizeCascadeIndexVar.Get();
    settings.debug = TranslucencyLightingVolumeDebugVar.Get() != 0;
    return settings;
}

DebugPrintSettings DebugPrintSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    DebugPrintSettings settings;
    settings.fontSize = DebugPrintFontSizeVar.Get();
    settings.fontSpacingX = DebugPrintFontSpacingXVar.Get();
    settings.fontSpacingY = DebugPrintFontSpacingYVar.Get();
    settings.maxCharacters = DebugPrintMaxCharactersVar.Get();
    settings.maxLines = DebugPrintMaxLinesVar.Get();
    settings.maxTriangles = DebugPrintMaxTrianglesVar.Get();
    settings.drawOccludedLines = DebugPrintDrawOccludedLinesVar.Get() != 0;
    return settings;
}

VolumetricCloudSettings VolumetricCloudSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    VolumetricCloudSettings settings;
    settings.enabled = VolumetricCloudVar.Get() != 0;
    settings.distanceToSampleMaxCount = VolumetricCloudDistanceToSampleMaxCountVar.Get();
    settings.sampleMinCount = static_cast<uint32>(VolumetricCloudSampleMinCountVar.Get());
    settings.sampleClampCount = static_cast<uint32>(VolumetricCloudSampleClampCountVar.Get());
    settings.viewRaySampleMaxCount = VolumetricCloudViewRaySampleMaxCountVar.Get();
    settings.nearSampleSpacing = VolumetricCloudNearSampleSpacingVar.Get();
    settings.reflectionRaySampleMaxCount = VolumetricCloudReflectionRaySampleMaxCountVar.Get();
    settings.stepSizeOnZeroConservativeDensity =
        static_cast<uint32>(VolumetricCloudStepSizeOnZeroConservativeDensityVar.Get());
    settings.shadowViewRaySampleMaxCount = VolumetricCloudShadowViewRaySampleMaxCountVar.Get();
    settings.shadowOccludedSampleReduction = VolumetricCloudShadowOccludedSampleReductionVar.Get();
    settings.shadowReflectionRaySampleMaxCount =
        VolumetricCloudShadowReflectionRaySampleMaxCountVar.Get();
    settings.distantSkyLightSampling = VolumetricCloudDistantSkyLightSamplingVar.Get() != 0;
    settings.atmosphericLightsSampling = VolumetricCloudAtmosphericLightsSamplingVar.Get() != 0;
    settings.aerialPerspectiveSampling = VolumetricCloudAerialPerspectiveSamplingVar.Get() != 0;
    settings.highQualityAerialPerspective =
        VolumetricCloudHighQualityAerialPerspectiveVar.Get() != 0;
    settings.disableCompute = VolumetricCloudDisableComputeVar.Get() != 0;
    settings.emptySpaceSkipping = VolumetricCloudEmptySpaceSkippingVar.Get() != 0;
    settings.localLightsSampling = VolumetricCloudEnableLocalLightsSamplingVar.Get() != 0;
    settings.localLightsShadowSampleCount = VolumetricCloudLocalLightsShadowSampleCountVar.Get();
    settings.emptySpaceSkippingVolumeDepthKm =
        VolumetricCloudEmptySpaceSkippingVolumeDepthVar.Get();
    settings.emptySpaceSkippingStartTracingSliceBias =
        VolumetricCloudEmptySpaceSkippingStartTracingSliceBiasVar.Get();
    settings.emptySpaceSkippingSampleCorners =
        VolumetricCloudEmptySpaceSkippingSampleCornersVar.Get() != 0;
    settings.applyFogLate = VolumetricCloudApplyFogLateVar.Get() != 0;
    settings.applyFogOnAllPixel = VolumetricCloudApplyFogOnAllPixelVar.Get() != 0;
    settings.softBlendingDistanceOnTranslucentKm =
        VolumetricCloudSoftBlendingDistanceOnTranslucentVar.Get();
    settings.applyFogLateCloudOnTranslucent =
        VolumetricCloudApplyFogLateCloudOnTranslucentVar.Get() != 0;
    settings.renderTargetMode = static_cast<uint32>(VolumetricRenderTargetModeVar.Get());
    settings.renderTargetScale = VolumetricRenderTargetScaleVar.Get();
    settings.minDistanceKmToEnableReprojection =
        VolumetricRenderTargetMinDistanceKmToEnableReprojectionVar.Get();
    settings.reprojectionBoxConstraint =
        VolumetricRenderTargetReprojectionBoxConstraintVar.Get() != 0;
    settings.minDistanceKmToDisableDisocclusion =
        VolumetricRenderTargetMinDistanceKmToDisableDisocclusionVar.Get();
    settings.shadowMap = VolumetricCloudShadowMapVar.Get() != 0;
    settings.shadowMapSnapLength = VolumetricCloudShadowMapSnapLengthVar.Get();
    settings.shadowMapSnapToPixelGrid = VolumetricCloudShadowMapSnapToPixelGridVar.Get() != 0;
    settings.shadowMapRaySampleMaxCount = VolumetricCloudShadowMapRaySampleMaxCountVar.Get();
    settings.shadowMapLightDistanceOverride =
        VolumetricCloudShadowMapLightDistanceOverrideVar.Get();
    settings.shadowMapRaySampleHorizonMultiplier =
        VolumetricCloudShadowMapRaySampleHorizonMultiplierVar.Get();
    settings.shadowMapMaxResolution =
        static_cast<uint32>(VolumetricCloudShadowMapMaxResolutionVar.Get());
    settings.shadowMapSpatialFiltering =
        static_cast<uint32>(VolumetricCloudShadowMapSpatialFilteringVar.Get());
    settings.shadowMapTemporalNewFrameWeight =
        VolumetricCloudShadowMapTemporalNewFrameWeightVar.Get();
    settings.sampleAtmosphericLightShadowmap =
        VolumetricCloudSampleAtmosphericLightShadowmapVar.Get() != 0;
    settings.cloudShadowOnForwardLitTranslucent =
        SupportCloudShadowOnForwardLitTranslucentVar.Get() != 0;
    settings.cloudShadowOnSingleLayerWater = SingleLayerWaterSupportCloudShadowVar.Get() != 0;
    settings.skyAo = VolumetricCloudSkyAoVar.Get() != 0;
    settings.skyAoSnapLength = VolumetricCloudSkyAoSnapLengthVar.Get();
    settings.skyAoMaxResolution = static_cast<uint32>(VolumetricCloudSkyAoMaxResolutionVar.Get());
    settings.skyAoTraceSampleCount =
        static_cast<uint32>(VolumetricCloudSkyAoTraceSampleCountVar.Get());
    settings.skyAoFiltering = VolumetricCloudSkyAoFilteringVar.Get() != 0;
    settings.skyCaptureResolutionDivider =
        static_cast<uint32>(SkyLightCloudResolutionDividerVar.Get());
    settings.skyCaptureShadowFromOpaque = SkyLightShadowFromOpaqueVar.Get() != 0;
    return settings;
}

VoxelConeTracingSettings VoxelConeTracingSettingsFromCVars() noexcept {
    using namespace renderer_settings_detail;
    VoxelConeTracingSettings settings;
    settings.integrationMode = static_cast<uint32>(VoxelGiIntegrationModeVar.Get());
    settings.bounces = static_cast<uint32>(VoxelGiBouncesVar.Get());
    settings.coneMaxLength = VoxelGiConeMaxLengthVar.Get();
    settings.minVoxelSize = VoxelGiMinVoxelSizeVar.Get();
    settings.levels = static_cast<uint32>(VoxelGiLevelsVar.Get());
    settings.pagesPerAxis = static_cast<uint32>(VoxelGiPagesPerAxisVar.Get());
    settings.brickPoolResolution = static_cast<uint32>(VoxelGiBrickPoolVar.Get());
    settings.brickUpdatesPerFrame = static_cast<uint32>(VoxelGiBrickUpdatesVar.Get());
    settings.injectionMultiplier = VoxelGiInjectionMultiplierVar.Get();
    settings.emissiveMultiplier = VoxelGiEmissiveMultiplierVar.Get();
    settings.skyColorMultiplier = VoxelGiSkyColorMultiplierVar.Get();
    settings.specularAmplifier = VoxelGiSpecularAmplifierVar.Get();
    settings.diffuseBias = VoxelGiDiffuseBiasVar.Get();
    settings.ssaoAmount = VoxelGiSsaoAmountVar.Get();
    settings.translucencyVolume = VoxelGiTranslucencyVolumeVar.Get() != 0;
    settings.temporalFilter = VoxelGiTemporalFilterVar.Get() != 0;
    settings.halfResolution = VoxelGiHalfResolutionVar.Get() != 0;
    settings.relightBudget = static_cast<uint32>(VoxelGiRelightBudgetVar.Get());
    settings.directional = VoxelGiDirectionalVar.Get() != 0;
    settings.sunShadowMap = VoxelGiSunShadowMapVar.Get() != 0;
    return settings;
}

LightGridSettings LightGridSettingsFromCVars() noexcept {
    LightGridSettings settings;
    settings.pixelSize = static_cast<uint32>(renderer_settings_detail::LightGridPixelSizeVar.Get());
    settings.sizeZ = static_cast<uint32>(renderer_settings_detail::LightGridSizeZVar.Get());
    settings.maxLightsPerCell =
        static_cast<uint32>(renderer_settings_detail::LightGridMaxLightsPerCellVar.Get());
    settings.maxCullingDistance =
        static_cast<double>(renderer_settings_detail::LightCullingMaxDistanceVar.Get());
    settings.contactShadows = renderer_settings_detail::ContactShadowsVar.Get() != 0;
    return settings;
}

SubsurfaceSamplingChannel SubsurfaceSamplingChannelSetting() noexcept {
    return static_cast<SubsurfaceSamplingChannel>(
        renderer_settings_detail::SubsurfaceSamplingChannelVar.Get());
}

bool DepthPrepassSetting() noexcept {
    return renderer_settings_detail::DepthPrepassVar.Get() != 0;
}

bool DBufferDecalsSetting() noexcept {
    return renderer_settings_detail::DBufferDecalsVar.Get() != 0;
}

uint32 ToonProfileResolutionSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::ToonProfileResolutionVar.Get());
}

uint32 SpecularProfileResolutionSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::SpecularProfileResolutionVar.Get());
}

bool ToonUnifiedDiffuseSetting() noexcept {
    return renderer_settings_detail::ToonUnifiedDiffuseVar.Get() != 0;
}

bool ToonReflectionQuantizationSetting() noexcept {
    return renderer_settings_detail::ToonReflectionQuantizationVar.Get() != 0;
}

bool LayeredSurfaceStorageSetting() noexcept {
    return renderer_settings_detail::LayeredSurfaceStorageVar.Get() != 0;
}

bool SupportPrimitiveAlphaHoldoutSetting() noexcept {
    return renderer_settings_detail::SupportPrimitiveAlphaHoldoutVar.Get() != 0;
}

uint32 MsaaCountSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::MsaaCountVar.Get());
}

RenderPath RenderPathSetting() noexcept {
    return static_cast<RenderPath>(renderer_settings_detail::RenderPathVar.Get());
}

bool TemporalUpsamplingSetting() noexcept {
    return renderer_settings_detail::TemporalUpsamplingVar.Get() != 0;
}

TemporalUpscalerMethod TemporalUpscalerSetting() noexcept {
    return static_cast<TemporalUpscalerMethod>(renderer_settings_detail::TemporalUpscalerVar.Get());
}

UpscalerQualityMode UpscalerQualitySetting() noexcept {
    return static_cast<UpscalerQualityMode>(renderer_settings_detail::UpscalerQualityVar.Get());
}

float FsrSharpnessSetting() noexcept {
    return renderer_settings_detail::FsrSharpnessVar.Get();
}

DlssModel DlssModelSetting() noexcept {
    return static_cast<DlssModel>(renderer_settings_detail::DlssModelVar.Get());
}

bool PropagateAlphaSetting() noexcept {
    return renderer_settings_detail::PropagateAlphaVar.Get() != 0;
}

int32 QuantizationDitherBitsSetting() noexcept {
    return renderer_settings_detail::QuantizationDitherBitsVar.Get();
}

float ScreenPercentageSetting() noexcept {
    return renderer_settings_detail::ScreenPercentageVar.Get();
}

float SubsurfaceTransmittanceDistanceSetting() noexcept {
    return renderer_settings_detail::SubsurfaceTransmittanceDistanceVar.Get();
}

bool SubsurfaceEnableSetting() noexcept {
    return renderer_settings_detail::SubsurfaceEnableVar.Get() != 0;
}

float SubsurfaceScaleSetting() noexcept {
    return renderer_settings_detail::SubsurfaceScaleVar.Get();
}

float PreExposureOverrideSetting() noexcept {
    return renderer_settings_detail::PreExposureOverrideVar.Get();
}

bool ApplyLocalExposureToBloomSetting() noexcept {
    return renderer_settings_detail::ApplyLocalExposureToBloomVar.Get() != 0;
}

PostProcessingResolution PostProcessingResolutionSetting() noexcept {
    return static_cast<PostProcessingResolution>(
        renderer_settings_detail::PostProcessingResolutionVar.Get());
}

BloomDownsampleMode PostDownsampleQualitySetting() noexcept {
    return renderer_settings_detail::PostDownsampleQualityVar.Get() != 0
               ? BloomDownsampleMode::High
               : BloomDownsampleMode::Bilinear;
}

BloomDownsampleMode PostDownsampleChainQualitySetting() noexcept {
    return renderer_settings_detail::PostDownsampleChainQualityVar.Get() != 0
               ? BloomDownsampleMode::High
               : BloomDownsampleMode::Bilinear;
}

float ExposureFusionTargetLuminanceSetting() noexcept {
    return renderer_settings_detail::ExposureFusionTargetLuminanceVar.Get();
}

int32 ExposureFusionLevelsSetting() noexcept {
    return renderer_settings_detail::ExposureFusionLevelsVar.Get();
}

PostChainSettings PostChainSettingsFromCVars() noexcept {
    PostChainSettings settings;
    settings.applyLocalExposureToBloom = ApplyLocalExposureToBloomSetting();
    settings.processingResolution = PostProcessingResolutionSetting();
    settings.downsampleQuality = PostDownsampleQualitySetting();
    settings.downsampleChainQuality = PostDownsampleChainQualitySetting();
    settings.exposureFusionTargetLuminance = ExposureFusionTargetLuminanceSetting();
    settings.exposureFusionLevels = ExposureFusionLevelsSetting();
    settings.localExposureVisualizationMode = LocalExposureVisualizationModeSetting();
    settings.eyeAdaptationVisualizeDebugType = EyeAdaptationVisualizeDebugTypeSetting();
    settings.visualizeLuminanceScale = EyeAdaptationVisualizeLuminanceScaleSetting();
    return settings;
}

void FillPostChainSettings(const PostChainSettings& settings, PostChainInputs& inputs) noexcept {
    inputs.applyLocalExposureToBloom = settings.applyLocalExposureToBloom;
    inputs.processingResolution = settings.processingResolution;
    inputs.downsampleQuality = settings.downsampleQuality;
    inputs.downsampleChainQuality = settings.downsampleChainQuality;
    inputs.exposureFusionTargetLuminance = settings.exposureFusionTargetLuminance;
    inputs.exposureFusionLevels = settings.exposureFusionLevels;
    inputs.localExposureVisualizationMode = settings.localExposureVisualizationMode;
    inputs.eyeAdaptationVisualizeDebugType = settings.eyeAdaptationVisualizeDebugType;
    inputs.visualizeLuminanceScale = settings.visualizeLuminanceScale;
}

int32 LocalExposureVisualizationModeSetting() noexcept {
    return renderer_settings_detail::LocalExposureVisualizationModeVar.Get();
}

int32 EyeAdaptationVisualizeDebugTypeSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationVisualizeDebugTypeVar.Get();
}

float EyeAdaptationVisualizeLuminanceScaleSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationVisualizeLuminanceScaleVar.Get();
}

int32 EyeAdaptationMethodOverrideSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationMethodOverrideVar.Get();
}

int32 EyeAdaptationQualitySetting() noexcept {
    return renderer_settings_detail::EyeAdaptationQualityVar.Get();
}

double EyeAdaptationLensAttenuationSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationLensAttenuationVar.Get();
}

double EyeAdaptationBlackHistogramBucketInfluenceSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationBlackHistogramBucketInfluenceVar.Get();
}

double EyeAdaptationExponentialTransitionDistanceSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationExponentialTransitionDistanceVar.Get();
}

bool AutoExposureExtendLuminanceRangeSetting() noexcept {
    return renderer_settings_detail::AutoExposureExtendLuminanceRangeVar.Get() != 0;
}

void FillViewExposureSettings(ViewExposureSettings& out) noexcept {
    out.methodOverride = EyeAdaptationMethodOverrideSetting();
    out.quality = EyeAdaptationQualitySetting();
    out.lensAttenuation = renderer_settings_detail::EyeAdaptationLensAttenuationVar.Get();
    out.blackHistogramBucketInfluence =
        renderer_settings_detail::EyeAdaptationBlackHistogramBucketInfluenceVar.Get();
    out.exponentialTransitionDistance =
        renderer_settings_detail::EyeAdaptationExponentialTransitionDistanceVar.Get();
    out.extendLuminanceRange = AutoExposureExtendLuminanceRangeSetting();
    out.luminanceMethod = renderer_settings_detail::AutoExposureLuminanceMethodVar.Get();
    out.curveLut = renderer_settings_detail::EyeAdaptationCurveLutVar.Get() != 0;
    out.curveLutSamples = renderer_settings_detail::EyeAdaptationCurveLutSamplesVar.Get();
    out.curveLutMinX = renderer_settings_detail::EyeAdaptationCurveLutMinXVar.Get();
    out.curveLutMaxX = renderer_settings_detail::EyeAdaptationCurveLutMaxXVar.Get();
    out.ignoreMaterials = renderer_settings_detail::AutoExposureIgnoreMaterialsVar.Get() != 0;
    out.ignoreMaterialsReconstruct =
        renderer_settings_detail::AutoExposureIgnoreMaterialsReconstructVar.Get() != 0;
    out.ignoreMaterialsPositionBias =
        renderer_settings_detail::AutoExposureIgnoreMaterialsPositionBiasVar.Get();
    out.ignoreMaterialsLuminanceScale =
        renderer_settings_detail::AutoExposureIgnoreMaterialsLuminanceScaleVar.Get();
    out.ignoreMaterialsMinBaseColorLuminance =
        renderer_settings_detail::AutoExposureIgnoreMaterialsMinBaseColorLuminanceVar.Get();
    out.ignoreMaterialsPrecalculated =
        renderer_settings_detail::AutoExposureIgnoreMaterialsPrecalculatedVar.Get() != 0;
    out.ignoreMaterialsDownscaleFactor =
        renderer_settings_detail::AutoExposureIgnoreMaterialsDownscaleFactorVar.Get();
    out.ignoreMaterialsDebug =
        renderer_settings_detail::AutoExposureIgnoreMaterialsDebugVar.Get() != 0;
}

int32 AutoExposureLuminanceMethodSetting() noexcept {
    return renderer_settings_detail::AutoExposureLuminanceMethodVar.Get();
}

bool EyeAdaptationCurveLutSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationCurveLutVar.Get() != 0;
}

int32 EyeAdaptationCurveLutSamplesSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationCurveLutSamplesVar.Get();
}

double EyeAdaptationCurveLutMinXSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationCurveLutMinXVar.Get();
}

double EyeAdaptationCurveLutMaxXSetting() noexcept {
    return renderer_settings_detail::EyeAdaptationCurveLutMaxXVar.Get();
}

bool SubsurfaceHalfResSetting() noexcept {
    return renderer_settings_detail::SubsurfaceHalfResVar.Get() != 0;
}

float SubsurfaceSubpixelThresholdSetting() noexcept {
    return renderer_settings_detail::SubsurfaceSubpixelThresholdVar.Get();
}

uint32 SubsurfaceSampleSetSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::SubsurfaceSampleSetVar.Get());
}

bool SubsurfaceBilinearFilterSetting() noexcept {
    return renderer_settings_detail::SubsurfaceFilterVar.Get() != 0;
}

bool SubsurfaceHalfResForceSeparableSetting() noexcept {
    return renderer_settings_detail::SubsurfaceHalfResForceSeparableVar.Get() != 0;
}

uint32 SubsurfaceBurleyQualitySetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::SubsurfaceBurleyQualityVar.Get());
}

uint32 SubsurfaceBurleyNumSamplesOverrideSetting() noexcept {
    return static_cast<uint32>(
        renderer_settings_detail::SubsurfaceBurleyNumSamplesOverrideVar.Get());
}

uint32 SubsurfaceBurleyMinMipsTileCountSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::SubsurfaceBurleyMinMipsTileCountVar.Get());
}

bool SubsurfaceBurleyProfileIdCacheSetting() noexcept {
    return renderer_settings_detail::SubsurfaceBurleyProfileIdCacheVar.Get() != 0;
}

bool SubsurfaceBurleyBilateralNormalSetting() noexcept {
    return renderer_settings_detail::SubsurfaceBurleyBilateralFilterVar.Get() != 0;
}

uint32 MaxAnisotropySetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::MaxAnisotropyVar.Get());
}

bool SparseVolumeTextureSetting() noexcept {
    return renderer_settings_detail::SparseVolumeTextureVar.Get() != 0;
}

SparseVolumeTextureStreamingSettings SparseVolumeTextureStreamingSetting() noexcept {
    using namespace renderer_settings_detail;
    SparseVolumeTextureStreamingSettings settings;
    settings.forceBlockingRequests = SvtStreamingForceBlockingRequestsVar.Get() != 0;
    settings.emptyPhysicalTileTextures = SvtStreamingEmptyPhysicalTileTexturesVar.Get() != 0;
    settings.maxPendingRequests = static_cast<uint32>(SvtStreamingMaxPendingRequestsVar.Get());
    settings.requestSizeKiB = SvtStreamingRequestSizeVar.Get();
    settings.bandwidthLimitMiB = SvtStreamingBandwidthLimitVar.Get();
    settings.instanceCleanupThreshold = SvtStreamingInstanceCleanupThresholdVar.Get();
    settings.instanceWindowSize = SvtStreamingInstanceWindowSizeVar.Get();
    settings.forceEstimateFrameRate = SvtStreamingForceEstimateFrameRateVar.Get() != 0;
    settings.requestSizeGranularity = SvtStreamingRequestSizeGranularityVar.Get();
    return settings;
}

graphics::SamplerDesc MaterialSharedSamplerDesc(graphics::AddressMode address) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::AnisotropicPoint;
    desc.addressU = address;
    desc.addressV = address;
    desc.addressW = address;
    desc.maxAnisotropy = 0;
    return desc;
}

bool TranslucencyStandardSeparatedSetting() noexcept {
    return renderer_settings_detail::TranslucencyStandardSeparatedVar.Get() != 0;
}

bool TranslucencySeparateSetting() noexcept {
    return renderer_settings_detail::TranslucencySeparateVar.Get() != 0;
}

float TranslucencyAutoBeforeDepthOfFieldSetting() noexcept {
    return renderer_settings_detail::TranslucencyAutoBeforeDepthOfFieldVar.Get();
}

bool SkyAtmosphereSampleLightShadowmapSetting() noexcept {
    return renderer_settings_detail::SkyAtmosphereSampleLightShadowmapVar.Get() != 0;
}

uint32 GpuSceneMaxInstancesSetting() noexcept {
    return static_cast<uint32>(renderer_settings_detail::GpuSceneMaxInstancesVar.Get());
}

uint32 GpuSceneCapacityFor(uint32 texelBufferElements) noexcept {
    const uint32 deviceRows = texelBufferElements / GpuSceneInstanceFloat4Count;
    const uint32 setting = GpuSceneMaxInstancesSetting();
    return deviceRows < setting ? deviceRows : setting;
}

} // namespace rocks::render
