#include <EditorFramework/Rendering/EditorViewSettings.h>

#include <Renderer/DisplayOutput.h>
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
    view.post.quantizationDitherBits = render::QuantizationDitherBitsSetting();
    // 노출 설정(51.4.6절 PP1f1·PP1f2 — render.eye_adaptation.*·render.auto_exposure.*)이다.
    render::FillViewExposureSettings(view.exposureSettings);
    render::FillViewDepthOfFieldSettings(view.depthOfFieldSettings);
    render::FillViewMotionBlurSettings(view.motionBlurSettings);
    render::FillViewCustomDepthSettings(view.customDepthSettings);
    render::FillViewReflectionMixingSettings(view.reflectionMixingSettings);
    render::FillViewPostMaterialSettings(view.postMaterialSettings);
    render::FillViewLensSettings(view.lensSettings);
    render::FillViewBloomSettings(view.bloomSettings);
    render::FillViewColorSettings(view.colorSettings);
    render::FillViewDisplayOutput(view.displayOutput, nullptr);
    // 편집 viewport는 UI가 합성하는 SDR 텍스처에 그린다. HDR·선형 출력을 강제한 설정은 게임
    // 화면에만 닿고 여기서는 sRGB다(51.8.5절 — UE도 에디터 viewport는 LDR 타깃이다).
    if (render::DisplayOutputFormat(view.displayOutput) != render::RendererDisplayFormat) {
        view.displayOutput.encoding = render::DisplayEncoding::Srgb;
    }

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
    settings.volumetricCloud = render::VolumetricCloudSettingsFromCVars();
    settings.system = render::RendererSystemSettingsFromCVars();
    render::UseEditorVirtualTextureBudget(settings.system.virtualTexture);
    return settings;
}

} // namespace rocks::editor
