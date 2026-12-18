#include <Core/Diagnostics/Log.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// HV 그림자 맵의 프레임 CPU 단계다(Docs/Design/Renderer 47.5e절 HV6a — UE
// RenderAdaptiveVolumetricShadowMapWithLiveShading의 광원 고르기·맵 설정). GPU 맵 pass는
// RendererHeterogeneousVolume.cpp다.

namespace rocks::render {

Result<void> Renderer::BuildHeterogeneousVolumeShadows(const RenderScene& scene) noexcept {
    // AVSM(종류 0)은 HV6b가 들인다 — 그 전에는 그리지 않고 한 번 알린다(조용히 Beer로 바꾸지
    // 않는다).
    if (heterogeneousVolume_.enabled && heterogeneousVolume_.shadows &&
        heterogeneousVolume_.shadowType != 1 && !heterogeneousVolumeShadowTypeReported_) {
        heterogeneousVolumeShadowTypeReported_ = true;
        Log::Warning(LogRenderer,
                     "Renderer heterogeneous volume shadows of type {Type} (adaptive volumetric "
                     "shadow map) are not drawn yet; set the type to 1 (Beer shadow map) "
                     "(reported once)",
                     heterogeneousVolume_.shadowType);
    }

    uint32 overLimit = 0;
    uint32 setupFailures = 0;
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
    return Result<void>::Success();
}

} // namespace rocks::render
