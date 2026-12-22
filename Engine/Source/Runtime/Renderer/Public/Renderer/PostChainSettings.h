#pragma once

#include <Base/Types.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostLocalExposure.h>

namespace rocks::render {

// 후처리 사슬의 렌더러 전역 설정이다(Docs/Design/Renderer 41.6c절 개정 606 — 51장 CVar). 렌더
// lane은 설정을 읽지 않으므로 게임 lane이 PostChainSettingsFromCVars()로 만들어 장면 프레임 설정에
// 싣고, 렌더 lane이 Renderer::SetPostChainSettings로 넘긴다. 기본값은 CVar 기본값과 같다.
//
// 사용 예(게임 lane):
//   SceneFrameSettings settings;
//   settings.postChain = render::PostChainSettingsFromCVars();
struct PostChainSettings {
    // bilateral 지역 노출을 bloom setup에도 곱하는가다(render.bloom.apply_local_exposure).
    bool applyLocalExposureToBloom = true;
    // 처리 해상도와 축소 품질이다(render.post_processing.quarter_resolution_downsample·
    // downsample_quality·downsample_chain_quality).
    PostProcessingResolution processingResolution = PostProcessingResolution::Half;
    BloomDownsampleMode downsampleQuality = BloomDownsampleMode::Bilinear;
    BloomDownsampleMode downsampleChainQuality = BloomDownsampleMode::High;
    // exposure fusion 목표 휘도와 피라미드 단 수다(render.local_exposure.fusion_target_luminance·
    // fusion_levels — 사슬이 단 수를 자른다).
    float exposureFusionTargetLuminance = DefaultExposureFusionTargetLuminance;
    int32 exposureFusionLevels = DefaultExposureFusionLevels;
    // 지역 노출 가시화 방식이다(render.local_exposure.visualization_mode — 사슬이 자른다).
    int32 localExposureVisualizationMode = 0;
    // HDR 가시화의 debug type과 휘도 배율이다(render.eye_adaptation.visualize_debug_type·
    // visualize_luminance_scale).
    int32 eyeAdaptationVisualizeDebugType = 0;
    float visualizeLuminanceScale = 1.0f;
};

} // namespace rocks::render
