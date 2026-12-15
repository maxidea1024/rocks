#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <ShaderCore/ShaderLibrary.h>

// 장면 연결의 셰이더 묶음 판정이다(Docs/Design/MaterialSystem 11.6절). 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks {

const char* RenderSceneShaderReadinessName(RenderSceneShaderReadiness readiness) noexcept {
    switch (readiness) {
    case RenderSceneShaderReadiness::NotSource:
        return "NotSource";
    case RenderSceneShaderReadiness::Waiting:
        return "Waiting";
    case RenderSceneShaderReadiness::Ready:
        return "Ready";
    case RenderSceneShaderReadiness::ProviderFailed:
        return "ProviderFailed";
    case RenderSceneShaderReadiness::ProviderUnknown:
        return "ProviderUnknown";
    case RenderSceneShaderReadiness::NoArtifact:
        return "NoArtifact";
    }

    return "unknown";
}

RenderSceneShaderReadiness
JudgeRenderSceneShaderReadiness(const render::EngineShaderHost* host,
                                const render::RenderMaterialDesc* defaultDesc) noexcept {
    if (host == nullptr) {
        return RenderSceneShaderReadiness::NotSource;
    }

    const render::ProjectBundlePublication& published = host->ProjectBundles();
    // 형식·목록을 따로 읽으므로 앞뒤 세대가 다르면 이번 판정은 기다림이다(다음 프레임에 다시 본다).
    const uint64 generation = published.Generation();
    const render::ProjectBundleSource source = published.Source();
    if (source == render::ProjectBundleSource::Cooked) {
        return RenderSceneShaderReadiness::NotSource;
    }

    if (source == render::ProjectBundleSource::None) {
        // lane이 아직 열리지 않았다 — 공급자만 있는 실행이면 원천 모드로 보고 기다린다.
        const bool sourceOnly = host->Provider() != nullptr && host->CookedLibraries() == nullptr;
        return sourceOnly ? RenderSceneShaderReadiness::Waiting
                          : RenderSceneShaderReadiness::NotSource;
    }

    if (defaultDesc == nullptr) {
        return RenderSceneShaderReadiness::Waiting;
    }

    char format[shader::MaxShaderFormatIdBytes];
    published.CopyFormatId(format);
    const StringView formatId(format);
    const material::MaterialFormatArtifact* chosen = material::SelectMaterialArtifact(
        defaultDesc->formatArtifacts, formatId, material::MaterialQualityLevel::None);
    if (chosen == nullptr || chosen->artifact >= defaultDesc->artifacts.Size()) {
        return RenderSceneShaderReadiness::NoArtifact;
    }

    const uint64 bundle =
        shader::MaterialShaderBundleId(defaultDesc->artifacts[chosen->artifact].shaderSetId);
    const bool contained = published.Contains(bundle);
    if (published.Generation() != generation) {
        return RenderSceneShaderReadiness::Waiting;
    }

    if (contained) {
        return RenderSceneShaderReadiness::Ready;
    }

    const render::ShaderProvider* provider = host->Provider();
    const render::MaterialBundleProvision provision =
        provider != nullptr ? provider->BundleProvision(formatId, bundle)
                            : render::MaterialBundleProvision::Unknown;
    RenderSceneShaderReadiness verdict = RenderSceneShaderReadiness::Waiting;
    if (provision == render::MaterialBundleProvision::Failed) {
        verdict = RenderSceneShaderReadiness::ProviderFailed;
    } else if (provision == render::MaterialBundleProvision::Unknown) {
        verdict = RenderSceneShaderReadiness::ProviderUnknown;
    }

    return verdict;
}

} // namespace rocks
