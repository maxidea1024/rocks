#include "PostSuperResolutionCVars.h"

#include <Config/CVar.h>
#include <Config/CVarGroup.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/RendererSettings.h>

// temporal super resolution 설정이다(Docs/Design/Renderer 54.1절 TS1 — UE r.TSR.*). 범위 밖 대입은
// 거부한다.
namespace rocks::render {

namespace post_super_resolution_cvars_detail {

constexpr PostSuperResolutionSettings Defaults;

constinit CVar<float> SampleCountVar =
    cvar::Var("render.tsr.history.sample_count", Defaults.historySampleCount)
        .Help("Samples accumulated per output pixel. Higher values give a smoother still image and "
              "react slower (UE r.TSR.History.SampleCount).")
        .Range(SuperResolutionMinSampleCount, SuperResolutionMaxSampleCount);

constinit CVar<float> ScreenPercentageVar =
    cvar::Var("render.tsr.history.screen_percentage", Defaults.historyScreenPercentage)
        .Help("Size of the accumulated history in percent of the output size. 200 keeps moving "
              "images sharper and costs memory and GPU time (UE r.TSR.History.ScreenPercentage).")
        .Range(100.0f, 200.0f);

constinit CVar<bool> R11G11B10Var =
    cvar::Var("render.tsr.history.r11g11b10", Defaults.historyR11G11B10)
        .Help("Store the history color in R11G11B10Float instead of RGBA16Float. Views that "
              "propagate alpha always use RGBA16Float (UE r.TSR.History.R11G11B10).");

constinit CVar<int32> UpdateQualityVar =
    cvar::Var("render.tsr.history.update_quality",
              static_cast<int32>(Defaults.historyUpdateQuality))
        .Help("Quality of the history update: 0 low (no spatial anti-aliasing of rejected pixels), "
              "1 medium, 2 high, 3 epic (UE r.TSR.History.UpdateQuality).")
        .Range(0, static_cast<int32>(LastSuperResolutionUpdateQuality));

constinit CVar<int32> RejectionModeVar =
    cvar::Var("render.tsr.rejection.mode", static_cast<int32>(Defaults.rejectionMode))
        .Help("How changed shading replaces the history: 0 responsive, 1 stable (UE "
              "r.TSR.ShadingRejection.Mode).")
        .Range(0, static_cast<int32>(LastSuperResolutionRejectionMode));

constinit CVar<float> RejectionSampleCountVar =
    cvar::Var("render.tsr.rejection.sample_count", Defaults.rejectionSampleCount)
        .Help("Samples kept in a pixel after its shading changed, 0 keeps none (UE "
              "r.TSR.ShadingRejection.SampleCount).")
        .Range(0.0f, 32.0f);

constinit CVar<float> RejectionExposureOffsetVar =
    cvar::Var("render.tsr.rejection.exposure_offset", Defaults.rejectionExposureOffset)
        .Help("Exposure offset in EV of the colors compared to find changed shading. Raise it if "
              "changes in very dark scenes are missed (UE r.TSR.ShadingRejection.ExposureOffset).")
        .Range(-20.0f, 20.0f);

constinit CVar<int32> RejectionAntiAliasingQualityVar =
    cvar::Var("render.tsr.rejection.anti_aliasing_quality",
              static_cast<int32>(Defaults.rejectionAntiAliasingQuality))
        .Help("Quality of the spatial anti-aliasing of rejected pixels, used as 1 or 2 (UE "
              "r.TSR.RejectionAntiAliasingQuality).")
        .Range(0, static_cast<int32>(LastSuperResolutionAntiAliasingQuality));

constinit CVar<bool> FlickeringVar =
    cvar::Var("render.tsr.flickering.enabled", Defaults.flickering)
        .Help("Suppress the flickering of patterns finer than the render resolution (UE "
              "r.TSR.ShadingRejection.Flickering).");

constinit CVar<float> FlickeringFrameRateCapVar =
    cvar::Var("render.tsr.flickering.frame_rate_cap", Defaults.flickeringFrameRateCap)
        .Help("Frame rate in frames per second at which render.tsr.flickering.period is counted "
              "(UE r.TSR.ShadingRejection.Flickering.FrameRateCap).")
        .Range(1.0f, 1000.0f);

constinit CVar<bool> FlickeringAdjustVar =
    cvar::Var("render.tsr.flickering.adjust_to_frame_rate", Defaults.flickeringAdjustToFrameRate)
        .Help("Shorten the flickering period when the frame rate is lower than the cap (UE "
              "r.TSR.ShadingRejection.Flickering.AdjustToFrameRate).");

constinit CVar<float> FlickeringPeriodVar =
    cvar::Var("render.tsr.flickering.period", Defaults.flickeringPeriod)
        .Help("Changes that repeat within this many frames count as flickering, 0 off (UE "
              "r.TSR.ShadingRejection.Flickering.Period).")
        .Range(0.0f, 60.0f);

constinit CVar<float> FlickeringMaxParallaxVar =
    cvar::Var("render.tsr.flickering.max_parallax_velocity", Defaults.flickeringMaxParallaxVelocity)
        .Help("Pixels that move faster than this by parallax, in 1080p pixels per frame, are never "
              "treated as flickering (UE r.TSR.ShadingRejection.Flickering.MaxParallaxVelocity).")
        .Range(0.01f, 1000.0f);

constinit CVar<float> WeightClampingSampleCountVar =
    cvar::Var("render.tsr.velocity.weight_clamping_sample_count",
              Defaults.velocityWeightClampingSampleCount)
        .Help("Samples kept in a moving pixel once it reaches "
              "render.tsr.velocity.weight_clamping_pixel_speed (UE "
              "r.TSR.Velocity.WeightClampingSampleCount).")
        .Range(0.0f, 32.0f);

constinit CVar<float> WeightClampingPixelSpeedVar =
    cvar::Var("render.tsr.velocity.weight_clamping_pixel_speed",
              Defaults.velocityWeightClampingPixelSpeed)
        .Help("Speed in output pixels per frame at which a moving pixel keeps only "
              "render.tsr.velocity.weight_clamping_sample_count samples (UE "
              "r.TSR.Velocity.WeightClampingPixelSpeed).")
        .Range(0.001f, 1000.0f);

constinit CVar<bool> ForceSeparateTranslucencyVar =
    cvar::Var("render.tsr.force_separate_translucency", Defaults.forceSeparateTranslucency)
        .Help("Draw After DOF translucency separately in views that use temporal super resolution "
              "even if separate translucency is off (UE r.TSR.ForceSeparateTranslucency).");

constinit CVar<bool> LensDistortionVar =
    cvar::Var("render.tsr.lens_distortion", Defaults.lensDistortion)
        .Help("Apply the lens distortion while the history is accumulated instead of resampling "
              "the finished image. Views that draw selection outlines, editor or debug elements, "
              "or read scene textures after tone mapping still distort the finished image (UE "
              "r.TSR.LensDistortion).");

constinit CVar<bool> ReprojectionFieldVar =
    cvar::Var("render.tsr.reprojection_field.enabled", Defaults.reprojectionField)
        .Help("Move the history with finer detail than a render pixel: rotating surfaces stay "
              "sharp and moving outlines do not show render pixel steps (UE "
              "r.TSR.ReprojectionField).");

constinit CVar<float> ReprojectionFieldSpeedVar =
    cvar::Var("render.tsr.reprojection_field.anti_alias_pixel_speed",
              Defaults.reprojectionFieldAntiAliasPixelSpeed)
        .Help("Outline pixels are split along the edge once the two surfaces move apart faster "
              "than this, in pixels per frame (UE r.TSR.ReprojectionField.AntiAliasPixelSpeed).")
        .Range(0.0f, 100.0f);

constinit CVar<bool> ResurrectionVar =
    cvar::Var("render.tsr.resurrection.enabled", Defaults.resurrection)
        .Help("Keep a few older frames and reuse them where they match the current image better "
              "than the previous frame, for instance behind an object that passed by. Costs "
              "memory for every kept frame (UE r.TSR.Resurrection).");

constinit CVar<int32> ResurrectionCountVar =
    cvar::Var("render.tsr.resurrection.persistent_frame_count",
              static_cast<int32>(Defaults.resurrectionPersistentFrameCount))
        .Help("Number of older frames kept, rounded up to an even number (UE "
              "r.TSR.Resurrection.PersistentFrameCount).")
        .Range(static_cast<int32>(SuperResolutionMinPersistentFrames),
               static_cast<int32>(SuperResolutionMaxPersistentFrames));

constinit CVar<int32> ResurrectionIntervalVar =
    cvar::Var("render.tsr.resurrection.persistent_frame_interval",
              static_cast<int32>(Defaults.resurrectionPersistentFrameInterval))
        .Help("Frames between two kept frames, rounded up to an odd number (UE "
              "r.TSR.Resurrection.PersistentFrameInterval).")
        .Range(static_cast<int32>(SuperResolutionMinPersistentInterval),
               static_cast<int32>(SuperResolutionMaxPersistentInterval));

constinit CVar<bool> ThinGeometryVar =
    cvar::Var("render.tsr.thin_geometry.enabled", Defaults.thinGeometry)
        .Help("Find leaves, wires and other geometry thinner than a pixel and keep more of their "
              "history so that they do not flicker (UE r.TSR.ThinGeometryDetection).");

constinit CVar<int32> ThinRangeVar =
    cvar::Var("render.tsr.thin_geometry.shading_range",
              static_cast<int32>(Defaults.thinGeometryRange))
        .Help("Materials searched for thin geometry: 0 foliage, 1 foliage and hair, 2 all lit "
              "materials, 3 all lit materials with a weaker effect outside foliage. Views without "
              "a GBuffer find nothing with 0 and 1 (UE "
              "r.TSR.ThinGeometryDetection.Coverage.ShadingRange).")
        .Range(0, static_cast<int32>(LastSuperResolutionThinRange));

constinit CVar<float> ThinMaxRelaxationVar =
    cvar::Var("render.tsr.thin_geometry.max_relaxation_weight", Defaults.thinGeometryMaxRelaxation)
        .Help("How much history is kept where thin geometry covers a part of the pixels. The value "
              "scales a sum over the neighbors, so small values are strong (UE "
              "r.TSR.ThinGeometryDetection.Coverage.MaxRelaxationWeight).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ThinMinLineContrastVar =
    cvar::Var("render.tsr.thin_geometry.min_line_contrast", Defaults.thinGeometryMinLineContrast)
        .Help("Contrast to both sides above which a bright line is kept, 0 ignores bright lines "
              "(UE r.TSR.ThinGeometryDetection.Coverage.MinKeepLineContrast).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ThinLineFadeRateVar =
    cvar::Var("render.tsr.thin_geometry.line_fade_rate", Defaults.thinGeometryLineFadeRate)
        .Help("Chance per frame that a bright line that is no longer visible is forgotten (UE "
              "r.TSR.ThinGeometryDetection.HighContrastLineFadeRate).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ThinLineFadeRateInsideVar =
    cvar::Var("render.tsr.thin_geometry.line_fade_rate_inside",
              Defaults.thinGeometryLineFadeRateInside)
        .Help("The same chance inside areas partly covered by thin geometry (UE "
              "r.TSR.ThinGeometryDetection.HighContrastLineFadeRateInsideRegion).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ThinLineWeightVar =
    cvar::Var("render.tsr.thin_geometry.line_weight", Defaults.thinGeometryLineWeight)
        .Help("How much history is kept around bright lines (UE "
              "r.TSR.ThinGeometryDetection.HighContrastLineWeight).")
        .Range(0.0f, 1.0f);

constinit CVar<bool> ThinTrimRelaxationVar =
    cvar::Var("render.tsr.thin_geometry.trim_relaxation", Defaults.thinGeometryTrimRelaxation)
        .Help("Keep less history where separate translucency covers thin geometry (UE "
              "r.TSR.ThinGeometryDetection.WeightRelaxation).");

constinit CVar<float> ThinErrorMultiplierVar =
    cvar::Var("render.tsr.thin_geometry.error_multiplier", Defaults.thinGeometryErrorMultiplier)
        .Help("Depth difference to both sides, in pixel diameters, above which a surface counts as "
              "a line. Shading range 3 uses a twentieth of it (UE "
              "r.TSR.ThinGeometryDetection.ErrorMultiplier).")
        .Range(SuperResolutionMinThinErrorScale, SuperResolutionMaxThinErrorScale);

constinit CVar<bool> ThinAffectFlickeringVar =
    cvar::Var("render.tsr.thin_geometry.affect_flickering", Defaults.thinGeometryAffectFlickering)
        .Help("Let the flickering suppression see the history kept for thin geometry (UE "
              "r.TSR.ThinGeometryDetection.AntiFlickering).");

constinit CVar<float> ThinTranslucencyVar =
    cvar::Var("render.tsr.thin_geometry.reject_translucency",
              Defaults.thinGeometryTranslucencyThreshold)
        .Help("Share of the brightness that comes from separate translucency above which the next "
              "frame keeps no extra history, 0 off. Used only while "
              "render.tsr.thin_geometry.trim_relaxation is on (UE "
              "r.TSR.ThinGeometryDetection.RejectTranslucency).")
        .Range(0.0f, 1.0f);

constinit CVar<int32> VisualizationModeVar =
    cvar::Var("render.tsr.visualization_mode", Defaults.visualizationMode)
        .Help("Show what temporal super resolution does with the history, as colors over the image "
              "(UE r.TSR.Visualize): -3 reprojection field overview; -2 overview; -1 overview in "
              "views that turn the visualization on; 0 accumulated samples; 1 disocclusion; 2 "
              "history rejection; 3 history clamp; 4 resurrection; 5 resurrected frame; 6 spatial "
              "anti-aliasing; 7 flickering; 8 reprojection field; 9 field offset; 10 field offset "
              "coverage; 11 field anti-aliasing; 12 field null jacobian; 13 field clamped "
              "jacobian; 14 field dilated jacobian; 15 thin geometry.")
        .Range(FirstSuperResolutionVisualizationMode, LastSuperResolutionVisualizationMode);

// anti-aliasing 품질 묶음이다(54.10절 TS5e — UE BaseScalability.ini [AntiAliasingQuality@0..Cine]의
// r.TSR.*). 등급은 Low·Medium·High·Epic·Cine이다.
constinit cvar::CVarGroup AntiAliasingQualityGroup =
    cvar::Group("quality.anti_aliasing", DefaultAntiAliasingQualityLevel)
        .Help("Anti-aliasing scalability: 0 low, 1 medium, 2 high, 3 epic, 4 cinematic (UE "
              "AntiAliasingQuality)")
        .Level(0, {{R11G11B10Var, true},
                   {ScreenPercentageVar, 100.0f},
                   {UpdateQualityVar, 0},
                   {FlickeringVar, false},
                   {RejectionAntiAliasingQualityVar, 0},
                   {ReprojectionFieldVar, false},
                   {ResurrectionVar, false}})
        .Level(1, {{R11G11B10Var, true},
                   {ScreenPercentageVar, 100.0f},
                   {UpdateQualityVar, 1},
                   {FlickeringVar, false},
                   {RejectionAntiAliasingQualityVar, 1},
                   {ReprojectionFieldVar, false},
                   {ResurrectionVar, true}})
        .Level(2, {{R11G11B10Var, true},
                   {ScreenPercentageVar, 100.0f},
                   {UpdateQualityVar, 2},
                   {FlickeringVar, true},
                   {RejectionAntiAliasingQualityVar, 1},
                   {ReprojectionFieldVar, true},
                   {ResurrectionVar, true}})
        .Level(3, {{R11G11B10Var, true},
                   {ScreenPercentageVar, 200.0f},
                   {UpdateQualityVar, 3},
                   {FlickeringVar, true},
                   {RejectionAntiAliasingQualityVar, 2},
                   {ReprojectionFieldVar, true},
                   {ResurrectionVar, true}})
        .Level(4, {{R11G11B10Var, false},
                   {ScreenPercentageVar, 200.0f},
                   {UpdateQualityVar, 3},
                   {FlickeringVar, true},
                   {RejectionAntiAliasingQualityVar, 2},
                   {ReprojectionFieldVar, true},
                   {ResurrectionVar, true}});

} // namespace post_super_resolution_cvars_detail

Result<void> RegisterSuperResolutionCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_super_resolution_cvars_detail;
    return context.Register(
        cvars::SampleCountVar, cvars::ScreenPercentageVar, cvars::R11G11B10Var,
        cvars::UpdateQualityVar, cvars::RejectionModeVar, cvars::RejectionSampleCountVar,
        cvars::RejectionExposureOffsetVar, cvars::RejectionAntiAliasingQualityVar,
        cvars::FlickeringVar, cvars::FlickeringFrameRateCapVar, cvars::FlickeringAdjustVar,
        cvars::FlickeringPeriodVar, cvars::FlickeringMaxParallaxVar,
        cvars::WeightClampingSampleCountVar, cvars::WeightClampingPixelSpeedVar,
        cvars::ForceSeparateTranslucencyVar, cvars::LensDistortionVar, cvars::ReprojectionFieldVar,
        cvars::ReprojectionFieldSpeedVar, cvars::ResurrectionVar, cvars::ResurrectionCountVar,
        cvars::ResurrectionIntervalVar, cvars::ThinGeometryVar, cvars::ThinRangeVar,
        cvars::ThinMaxRelaxationVar, cvars::ThinMinLineContrastVar, cvars::ThinLineFadeRateVar,
        cvars::ThinLineFadeRateInsideVar, cvars::ThinLineWeightVar, cvars::ThinTrimRelaxationVar,
        cvars::ThinErrorMultiplierVar, cvars::ThinAffectFlickeringVar, cvars::ThinTranslucencyVar,
        cvars::VisualizationModeVar, cvars::AntiAliasingQualityGroup);
}

void FillSuperResolutionSettings(PostSuperResolutionSettings& out) noexcept {
    namespace cvars = post_super_resolution_cvars_detail;
    out.historySampleCount = cvars::SampleCountVar.Get();
    out.historyScreenPercentage = cvars::ScreenPercentageVar.Get();
    out.historyR11G11B10 = cvars::R11G11B10Var.Get();
    out.historyUpdateQuality = static_cast<uint32>(cvars::UpdateQualityVar.Get());
    out.rejectionMode = static_cast<SuperResolutionRejectionMode>(cvars::RejectionModeVar.Get());
    out.rejectionSampleCount = cvars::RejectionSampleCountVar.Get();
    out.rejectionExposureOffset = cvars::RejectionExposureOffsetVar.Get();
    out.rejectionAntiAliasingQuality =
        static_cast<uint32>(cvars::RejectionAntiAliasingQualityVar.Get());
    out.flickering = cvars::FlickeringVar.Get();
    out.flickeringFrameRateCap = cvars::FlickeringFrameRateCapVar.Get();
    out.flickeringAdjustToFrameRate = cvars::FlickeringAdjustVar.Get();
    out.flickeringPeriod = cvars::FlickeringPeriodVar.Get();
    out.flickeringMaxParallaxVelocity = cvars::FlickeringMaxParallaxVar.Get();
    out.velocityWeightClampingSampleCount = cvars::WeightClampingSampleCountVar.Get();
    out.velocityWeightClampingPixelSpeed = cvars::WeightClampingPixelSpeedVar.Get();
    out.forceSeparateTranslucency = cvars::ForceSeparateTranslucencyVar.Get();
    out.lensDistortion = cvars::LensDistortionVar.Get();
    out.reprojectionField = cvars::ReprojectionFieldVar.Get();
    out.reprojectionFieldAntiAliasPixelSpeed = cvars::ReprojectionFieldSpeedVar.Get();
    out.resurrection = cvars::ResurrectionVar.Get();
    out.resurrectionPersistentFrameCount = static_cast<uint32>(cvars::ResurrectionCountVar.Get());
    out.resurrectionPersistentFrameInterval =
        static_cast<uint32>(cvars::ResurrectionIntervalVar.Get());
    out.thinGeometry = cvars::ThinGeometryVar.Get();
    out.thinGeometryRange = static_cast<SuperResolutionThinRange>(cvars::ThinRangeVar.Get());
    out.thinGeometryMaxRelaxation = cvars::ThinMaxRelaxationVar.Get();
    out.thinGeometryMinLineContrast = cvars::ThinMinLineContrastVar.Get();
    out.thinGeometryLineFadeRate = cvars::ThinLineFadeRateVar.Get();
    out.thinGeometryLineFadeRateInside = cvars::ThinLineFadeRateInsideVar.Get();
    out.thinGeometryLineWeight = cvars::ThinLineWeightVar.Get();
    out.thinGeometryTrimRelaxation = cvars::ThinTrimRelaxationVar.Get();
    out.thinGeometryErrorMultiplier = cvars::ThinErrorMultiplierVar.Get();
    out.thinGeometryAffectFlickering = cvars::ThinAffectFlickeringVar.Get();
    out.thinGeometryTranslucencyThreshold = cvars::ThinTranslucencyVar.Get();
    out.visualizationMode = cvars::VisualizationModeVar.Get();
}

} // namespace rocks::render
