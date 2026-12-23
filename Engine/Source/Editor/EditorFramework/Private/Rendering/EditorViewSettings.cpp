#include <EditorFramework/Rendering/EditorViewSettings.h>

#include <Renderer/RendererSettings.h>

namespace rocks::editor {

void FillEditorViewSettings(render::ViewDesc& view) noexcept {
    // 렌더 경로는 설정 render.path다(Docs/Design/Renderer 28.6절).
    view.renderPath = render::RenderPathSetting();
    // TAA 방식은 설정 render.temporal_aa.upsampling이다(29.9절 RS6d2).
    view.post.temporalUpsampling = render::TemporalUpsamplingSetting();
    render::FillPostAntiAliasingSettings(view.post);
    // Subsurface 투과 기준 거리·산란·해상도·표본·Burley AFIS다(32.3절·32.6.13절·32.8절·32.9.2절).
    view.subsurfaceTransmittanceDistance = render::SubsurfaceTransmittanceDistanceSetting();
    view.subsurfaceEnable = render::SubsurfaceEnableSetting();
    view.subsurfaceScale = render::SubsurfaceScaleSetting();
    // 편집 viewport의 노출 전 배율은 직전 노출로 정한다(51.4.1절 PP1a — UE 실제 view), 고정값은
    // 설정 render.eye_adaptation.pre_exposure_override다.
    view.preExposureMode = render::PreExposureMode::Automatic;
    view.preExposureOverride = render::PreExposureOverrideSetting();
    // 노출 설정(51.4.6절 PP1f1·PP1f2 — render.eye_adaptation.*·render.auto_exposure.*)이다.
    render::FillViewExposureSettings(view.exposureSettings);
    render::FillViewDepthOfFieldSettings(view.depthOfFieldSettings);
    render::FillViewMotionBlurSettings(view.motionBlurSettings);
    render::FillViewCustomDepthSettings(view.customDepthSettings);
    render::FillViewPostMaterialSettings(view.postMaterialSettings);
    render::FillViewLensSettings(view.lensSettings);
    render::FillViewBloomSettings(view.bloomSettings);
    render::FillViewColorSettings(view.colorSettings);
    render::FillViewDisplayOutput(view.displayOutput, nullptr);
    view.subsurfaceHalfRes = render::SubsurfaceHalfResSetting();
    view.subsurfaceSubpixelThreshold = render::SubsurfaceSubpixelThresholdSetting();
    view.subsurfaceSampleSet = render::SubsurfaceSampleSetSetting();
    view.subsurfaceBilinearFilter = render::SubsurfaceBilinearFilterSetting();
    view.subsurfaceHalfResForceSeparable = render::SubsurfaceHalfResForceSeparableSetting();
    view.subsurfaceBurleyQuality = render::SubsurfaceBurleyQualitySetting();
    view.subsurfaceBurleyNumSamplesOverride = render::SubsurfaceBurleyNumSamplesOverrideSetting();
    view.subsurfaceBurleyMinMipsTileCount = render::SubsurfaceBurleyMinMipsTileCountSetting();
    view.subsurfaceBurleyProfileIdCache = render::SubsurfaceBurleyProfileIdCacheSetting();
    view.subsurfaceBurleyBilateralNormal = render::SubsurfaceBurleyBilateralNormalSetting();
    // 분리 반투명이다(28.4.1절 RS5c2·28.4.2절 RS5c3).
    view.translucencyStandardSeparated = render::TranslucencyStandardSeparatedSetting();
    view.translucencySeparate = render::TranslucencySeparateSetting();
    view.translucencyAutoBeforeDepthOfField = render::TranslucencyAutoBeforeDepthOfFieldSetting();
}

render::SceneFrameSettings EditorSceneFrameSettings() noexcept {
    render::SceneFrameSettings settings;
    settings.subsurfaceSamplingChannel = render::SubsurfaceSamplingChannelSetting();
    settings.maxAnisotropy = render::MaxAnisotropySetting();
    settings.sparseVolumeTextures = render::SparseVolumeTextureSetting();
    settings.sparseVolumeTextureStreaming = render::SparseVolumeTextureStreamingSetting();
    settings.terrain = render::TerrainRenderSettingsFromCVars();
    settings.postChain = render::PostChainSettingsFromCVars();
    settings.system = render::RendererSystemSettingsFromCVars();
    return settings;
}

} // namespace rocks::editor
