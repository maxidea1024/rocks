#include <Core/Diagnostics/Log.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// HV 그림자 맵의 프레임 CPU 단계다(Docs/Design/Renderer 47.5e절 HV6a·HV6b — UE
// RenderAdaptiveVolumetricShadowMapWithLiveShading의 광원 고르기·맵 설정). GPU 맵 pass는
// RendererHeterogeneousVolume.cpp다.

namespace rocks::render {

Result<void> Renderer::BuildHeterogeneousVolumeShadows(const RenderScene& scene) noexcept {
    uint32 overLimit = 0;
    uint32 setupFailures = 0;
    uint32 avsmTooLarge = 0;
    const Span<const ShadowViewSetup> shadowViews = shadows_.views.View();
    for (usize viewIndex = 0; viewIndex < viewCount_; ++viewIndex) {
        RenderViewResult& result = views_[viewIndex];
        const bool wanted = HeterogeneousVolumesWanted(heterogeneousVolume_, result.view,
                                                       result.reflectionCapture) &&
                            !result.skyLightCapture;
        if (auto built = BuildHeterogeneousVolumeShadowView(
                scene.HeterogeneousVolumes(), scene.Lights(), result.lights, result.lightGrid,
                shadowViews, static_cast<uint32>(viewIndex), heterogeneousVolume_, result.view,
                wanted, result.heterogeneousVolumeShadows);
            !built) {
            return built;
        }

        setupFailures += result.heterogeneousVolumeShadows.setupFailures;
        if (auto appended = AppendHeterogeneousVolumeShadowRecords(
                result.heterogeneousVolumeShadows, maxLightGridEntries_,
                result.lightGrid.forwardLightData, overLimit);
            !appended) {
            return appended;
        }

        avsmTooLarge += result.heterogeneousVolumeShadows.avsmTooLarge;
    }

    if (overLimit != lastHeterogeneousVolumeShadowOverLimit_ && overLimit > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume shadow maps do not fit the light data buffer "
                     "(device typed buffer of {Limit} elements) and their lights are drawn without "
                     "heterogeneous volume shadows",
                     overLimit, maxLightGridEntries_);
    }

    lastHeterogeneousVolumeShadowOverLimit_ = overLimit;
    if (setupFailures != lastHeterogeneousVolumeShadowSetupFailures_ && setupFailures > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume shadow maps could not be set up (degenerate "
                     "projection or missing shadow view) and their lights are drawn without "
                     "heterogeneous volume shadows",
                     setupFailures);
    }

    lastHeterogeneousVolumeShadowSetupFailures_ = setupFailures;
    // AVSM 맵 표본 자리 한도(47.5e절 HV6b — PixelOffset 26 bit)다.
    if (avsmTooLarge != lastHeterogeneousVolumeAvsmTooLarge_ && avsmTooLarge > 0) {
        Log::Warning(LogRenderer,
                     "{Count} heterogeneous volume adaptive shadow maps need more than 2^26 "
                     "samples (faces x resolution^2 x sample stride) or a buffer larger than the "
                     "device typed buffer of {Limit} elements, and their lights are drawn without "
                     "heterogeneous volume shadows; lower the shadow resolution or the maximum "
                     "sample count",
                     avsmTooLarge, maxLightGridEntries_);
    }

    lastHeterogeneousVolumeAvsmTooLarge_ = avsmTooLarge;
    return Result<void>::Success();
}

} // namespace rocks::render
