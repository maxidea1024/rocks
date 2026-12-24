#include "PostDepthOfFieldCVars.h"

#include <Base/NumericLimits.h>
#include <Config/CVar.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/RendererSettings.h>

// 설정 render.depth_of_field.*다(Docs/Design/Renderer 51.5.2절 PP2 — UE r.DepthOfFieldQuality·
// r.DepthOfField.DepthBlur.*·r.DOF.*). 범위 밖 대입은 거부한다.
namespace rocks::render {

namespace post_depth_of_field_cvars_detail {

constinit CVar<int32> QualityVar =
    cvar::Var("render.depth_of_field.quality", 2)
        .Help("Depth of field quality: 0 off, 1 to 4 on (UE r.DepthOfFieldQuality).")
        .Range(0, MaxDepthOfFieldQuality);

constinit CVar<float> DepthBlurAmountVar =
    cvar::Var("render.depth_of_field.depth_blur.amount", 1.0f)
        .Help("Scale (positive) or replacement in kilometers (negative) of the distance at which "
              "the depth blur reaches half of its radius; 0 turns the depth blur off (UE "
              "r.DepthOfField.DepthBlur.Amount).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<float> DepthBlurScaleVar =
    cvar::Var("render.depth_of_field.depth_blur.scale", 1.0f)
        .Help("Scale (positive) or replacement (negative) of the depth blur radius; 0 turns the "
              "depth blur off (UE r.DepthOfField.DepthBlur.Scale).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<float> DepthBlurResolutionScaleVar =
    cvar::Var("render.depth_of_field.depth_blur.resolution_scale", 1.0f)
        .Help("Depth blur radius scale per 1920 pixels of output width above 1920; values below 1 "
              "act as 1 (UE r.DepthOfField.DepthBlur.ResolutionScale).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<int32> GatherResolutionDivisorVar =
    cvar::Var("render.depth_of_field.gather.resolution_divisor", 2)
        .Help("Resolution divisor of the gather pass: 1 full resolution, 2 half resolution (UE "
              "r.DOF.Gather.ResolutionDivisor).")
        .Range(1, MaxDepthOfFieldResolutionDivisor);

constinit CVar<int32> GatherAccumulatorQualityVar =
    cvar::Var("render.depth_of_field.gather.accumulator_quality", 1)
        .Help("Quality of the gather accumulator: 0 low, 1 high, 2 cinematic (UE "
              "r.DOF.Gather.AccumulatorQuality).")
        .Range(0, MaxDepthOfFieldAccumulatorQuality);

constinit CVar<float> GatherDistinctionLimitVar =
    cvar::Var("render.depth_of_field.gather.distinction_limit", 0.0f)
        .Help("Discard bokeh that is not scattered but whose radius times brightness exceeds this "
              "limit; 0 disables it (UE r.DOF.Gather.DistinctionLimit).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<int32> GatherBokehVar =
    cvar::Var("render.depth_of_field.gather.bokeh", 1)
        .Help("Apply the diaphragm blade shape to the foreground and background gather (UE "
              "r.DOF.Gather.EnableBokehSettings).")
        .Range(0, 1);

constinit CVar<int32> GatherPostfilterMethodVar =
    cvar::Var("render.depth_of_field.gather.postfilter_method", 1)
        .Help("Filter after the gather: 0 none, 1 per channel 3x3 median, 2 per channel 3x3 "
              "maximum (UE r.DOF.Gather.PostfilterMethod).")
        .Range(0, MaxDepthOfFieldPostfilterMethod);

constinit CVar<int32> GatherRingCountVar =
    cvar::Var("render.depth_of_field.gather.ring_count", 5)
        .Help("Number of rings of the gather kernels (UE r.DOF.Gather.RingCount).")
        .Range(MinDepthOfFieldRingCount, MaxDepthOfFieldRingCount);

constinit CVar<int32> GatherMaxMipCountVar =
    cvar::Var("render.depth_of_field.gather.max_mip_count", 4)
        .Help("Largest number of mips of the gather input (UE r.DOF.Gather.MaxMipMapCount).")
        .Range(1, MaxDepthOfFieldMipCount);

constinit CVar<int32> ScatterForegroundCompositingVar =
    cvar::Var("render.depth_of_field.scatter.foreground_compositing", 1)
        .Help("Compositing of scattered foreground bokeh: 0 off, 1 additive (UE "
              "r.DOF.Scatter.ForegroundCompositing).")
        .Range(0, MaxDepthOfFieldForegroundCompositing);

constinit CVar<int32> ScatterBackgroundCompositingVar =
    cvar::Var("render.depth_of_field.scatter.background_compositing", 2)
        .Help("Compositing of scattered background bokeh: 0 off, 1 additive, 2 occluded by the "
              "gather (UE r.DOF.Scatter.BackgroundCompositing).")
        .Range(0, MaxDepthOfFieldBackgroundCompositing);

constinit CVar<int32> ScatterBokehVar = cvar::Var("render.depth_of_field.scatter.bokeh", 1)
                                            .Help("Apply the diaphragm blade shape to scattered "
                                                  "bokeh (UE r.DOF.Scatter.EnableBokehSettings).")
                                            .Range(0, 1);

constinit CVar<float> ScatterMinCocRadiusVar =
    cvar::Var("render.depth_of_field.scatter.min_coc_radius", 3.0f)
        .Help("Smallest circle of confusion radius that is scattered (UE "
              "r.DOF.Scatter.MinCocRadius).")
        .Range(MinDepthOfFieldScatterCocRadius, MaxDepthOfFieldScatterCocRadius);

constinit CVar<float> ScatterMaxSpriteRatioVar =
    cvar::Var("render.depth_of_field.scatter.max_sprite_ratio", 0.1f)
        .Help("Largest ratio of pixel quads that are scattered as sprites (UE "
              "r.DOF.Scatter.MaxSpriteRatio).")
        .Range(0.0f, 1.0f);

constinit CVar<float> ScatterNeighborCompareMaxColorVar =
    cvar::Var("render.depth_of_field.scatter.neighbor_compare_max_color", 10.0f)
        .Help("Color limit of the neighbor comparison that selects scattered pixels (UE "
              "r.DOF.Scatter.NeighborCompareMaxColor).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<int32> RecombineBokehVar =
    cvar::Var("render.depth_of_field.recombine.bokeh", 1)
        .Help("Apply the diaphragm blade shape to the slight out of focus blur of the recombine "
              "pass (UE r.DOF.Recombine.EnableBokehSettings).")
        .Range(0, 1);

constinit CVar<int32> RecombineQualityVar =
    cvar::Var("render.depth_of_field.recombine.quality", 2)
        .Help("Slight out of focus blur of the recombine pass: 0 none, 1 24 samples, 2 32 samples "
              "(UE r.DOF.Recombine.Quality).")
        .Range(0, MaxDepthOfFieldRecombineQuality);

constinit CVar<float> RecombineMinFullresBlurRadiusVar =
    cvar::Var("render.depth_of_field.recombine.min_fullres_blur_radius", 0.1f)
        .Help("Smallest blur radius in full resolution pixels for which depth of field runs (UE "
              "r.DOF.Recombine.MinFullresBlurRadius).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<int32> TemporalAAQualityVar =
    cvar::Var("render.depth_of_field.temporal_aa.quality", 1)
        .Help("Quality of the temporal pass that stabilizes the gather input (UE "
              "r.DOF.TemporalAAQuality).")
        .Range(0, 1);

constinit CVar<float> TemporalAACocBilateralFilterStrengthVar =
    cvar::Var("render.depth_of_field.temporal_aa.coc_bilateral_filter_strength", 0.0f)
        .Help("Strength of the circle of confusion bilateral filter of the temporal pass (UE "
              "r.DOF.TAA.CoCBilateralFilterStrength).")
        .Range(0.0f, 1.0f);

constinit CVar<float> SlightOutOfFocusHistoryRejectionBoostVar =
    cvar::Var("render.depth_of_field.temporal_aa.slight_out_of_focus_history_rejection_boost", 0.0f)
        .Help("How much slight out of focus pixels raise the history rejection of temporal "
              "anti-aliasing (UE r.DOF.TAA.SOFHistoryRejectionBoost).")
        .Range(-NumericLimits<float>::Max(), NumericLimits<float>::Max());

constinit CVar<float> MaxForegroundRadiusVar =
    cvar::Var("render.depth_of_field.kernel.max_foreground_radius", 0.025f)
        .Help("Largest foreground blur radius as a fraction of the screen width (UE "
              "r.DOF.Kernel.MaxForegroundRadius).")
        .Range(0.0f, 1.0f);

constinit CVar<float> MaxBackgroundRadiusVar =
    cvar::Var("render.depth_of_field.kernel.max_background_radius", 0.025f)
        .Help("Largest background blur radius as a fraction of the screen width (UE "
              "r.DOF.Kernel.MaxBackgroundRadius).")
        .Range(0.0f, 1.0f);

} // namespace post_depth_of_field_cvars_detail

Result<void> RegisterDepthOfFieldCVars(config::ConfigContext& context) noexcept {
    namespace cvars = post_depth_of_field_cvars_detail;
    return context.Register(
        cvars::QualityVar, cvars::DepthBlurAmountVar, cvars::DepthBlurScaleVar,
        cvars::DepthBlurResolutionScaleVar, cvars::GatherResolutionDivisorVar,
        cvars::GatherAccumulatorQualityVar, cvars::GatherDistinctionLimitVar, cvars::GatherBokehVar,
        cvars::GatherPostfilterMethodVar, cvars::GatherRingCountVar, cvars::GatherMaxMipCountVar,
        cvars::ScatterForegroundCompositingVar, cvars::ScatterBackgroundCompositingVar,
        cvars::ScatterBokehVar, cvars::ScatterMinCocRadiusVar, cvars::ScatterMaxSpriteRatioVar,
        cvars::ScatterNeighborCompareMaxColorVar, cvars::RecombineBokehVar,
        cvars::RecombineQualityVar, cvars::RecombineMinFullresBlurRadiusVar,
        cvars::TemporalAAQualityVar, cvars::TemporalAACocBilateralFilterStrengthVar,
        cvars::SlightOutOfFocusHistoryRejectionBoostVar, cvars::MaxForegroundRadiusVar,
        cvars::MaxBackgroundRadiusVar);
}

void FillViewDepthOfFieldSettings(ViewDepthOfFieldSettings& out) noexcept {
    namespace cvars = post_depth_of_field_cvars_detail;
    out.quality = cvars::QualityVar.Get();
    out.depthBlurAmount = cvars::DepthBlurAmountVar.Get();
    out.depthBlurScale = cvars::DepthBlurScaleVar.Get();
    out.depthBlurResolutionScale = cvars::DepthBlurResolutionScaleVar.Get();
    out.gatherResolutionDivisor = cvars::GatherResolutionDivisorVar.Get();
    out.gatherAccumulatorQuality = cvars::GatherAccumulatorQualityVar.Get();
    out.gatherDistinctionLimit = cvars::GatherDistinctionLimitVar.Get();
    out.gatherBokeh = cvars::GatherBokehVar.Get() != 0;
    out.gatherPostfilterMethod = cvars::GatherPostfilterMethodVar.Get();
    out.gatherRingCount = cvars::GatherRingCountVar.Get();
    out.gatherMaxMipCount = cvars::GatherMaxMipCountVar.Get();
    out.scatterForegroundCompositing = cvars::ScatterForegroundCompositingVar.Get();
    out.scatterBackgroundCompositing = cvars::ScatterBackgroundCompositingVar.Get();
    out.scatterBokeh = cvars::ScatterBokehVar.Get() != 0;
    out.scatterMinCocRadius = cvars::ScatterMinCocRadiusVar.Get();
    out.scatterMaxSpriteRatio = cvars::ScatterMaxSpriteRatioVar.Get();
    out.scatterNeighborCompareMaxColor = cvars::ScatterNeighborCompareMaxColorVar.Get();
    out.recombineBokeh = cvars::RecombineBokehVar.Get() != 0;
    out.recombineQuality = cvars::RecombineQualityVar.Get();
    out.recombineMinFullresBlurRadius = cvars::RecombineMinFullresBlurRadiusVar.Get();
    out.temporalAAQuality = cvars::TemporalAAQualityVar.Get();
    out.temporalAACocBilateralFilterStrength = cvars::TemporalAACocBilateralFilterStrengthVar.Get();
    out.slightOutOfFocusHistoryRejectionBoost =
        cvars::SlightOutOfFocusHistoryRejectionBoostVar.Get();
    out.maxForegroundRadius = cvars::MaxForegroundRadiusVar.Get();
    out.maxBackgroundRadius = cvars::MaxBackgroundRadiusVar.Get();
}

} // namespace rocks::render
