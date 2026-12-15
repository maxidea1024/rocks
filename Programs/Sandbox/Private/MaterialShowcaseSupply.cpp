#include "MaterialShowcaseSupply.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <MaterialRuntime/MaterialArtifactSelection.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ProjectBundlePublication.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 원천 모드 쇼케이스 공급 판정이다(Docs/Design/MaterialSystem 11.6절 MDS-4 세부). 규칙은 공개
// 헤더 주석을 따른다.
namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogShowcaseSupply{"Sandbox.Showcase"};

// 머티리얼 하나의 판정과 Failed일 때의 까닭이다(로그 — 영어).
struct SupplyVerdict {
    ShowcaseSupplyState state = ShowcaseSupplyState::Loading;
    const char* reason = "";
};

SupplyVerdict JudgeShowcaseMaterial(const rocks::RenderSceneConnection& connection,
                                    const rocks::render::ProjectBundlePublication& published,
                                    const rocks::render::ShaderProvider* provider,
                                    rocks::StringView formatId, rocks::AssetId material) noexcept {
    rocks::MaterialRenderInfo info;
    if (!connection.FindMaterial(material, info)) {
        return {ShowcaseSupplyState::Loading, ""};
    }

    if (info.state == rocks::MaterialRenderState::Failed) {
        return {ShowcaseSupplyState::Failed, "the material did not load"};
    }

    if (info.state != rocks::MaterialRenderState::Ready || info.desc == nullptr) {
        return {ShowcaseSupplyState::Loading, ""};
    }

    const rocks::render::RenderMaterialDesc& desc = *info.desc;
    const rocks::material::MaterialFormatArtifact* chosen = rocks::material::SelectMaterialArtifact(
        desc.formatArtifacts, formatId, rocks::material::MaterialQualityLevel::None);
    if (chosen == nullptr || chosen->artifact >= desc.artifacts.Size()) {
        return {ShowcaseSupplyState::Failed, "no artifact for the published shader format"};
    }

    const rocks::uint64 bundle =
        rocks::shader::MaterialShaderBundleId(desc.artifacts[chosen->artifact].shaderSetId);
    if (published.Contains(bundle)) {
        return {ShowcaseSupplyState::Supplied, ""};
    }

    const rocks::render::MaterialBundleProvision provision =
        provider != nullptr ? provider->BundleProvision(formatId, bundle)
                            : rocks::render::MaterialBundleProvision::Unknown;
    switch (provision) {
    case rocks::render::MaterialBundleProvision::Pending:
    case rocks::render::MaterialBundleProvision::Ready:
        return {ShowcaseSupplyState::Compiling, ""};
    case rocks::render::MaterialBundleProvision::Failed:
        return {ShowcaseSupplyState::Failed, "the shader provider failed to compile its bundle"};
    case rocks::render::MaterialBundleProvision::Unknown:
        break;
    }

    // 구독자는 항목을 넘겨받는 즉시 snapshot을 올리고 머티리얼 Ready는 그 뒤다 — Ready인데
    // 공급자가 모르면 공급이 빠졌다(구독자가 이미 Error를 남겼다).
    return {ShowcaseSupplyState::Failed, "the shader provider does not know its bundle"};
}

} // namespace

const char* ShowcaseSupplyStateName(ShowcaseSupplyState state) noexcept {
    switch (state) {
    case ShowcaseSupplyState::Loading:
        return "Loading";
    case ShowcaseSupplyState::Compiling:
        return "Compiling";
    case ShowcaseSupplyState::Supplied:
        return "Supplied";
    case ShowcaseSupplyState::Failed:
        return "Failed";
    }

    return "unknown";
}

MaterialShowcaseSupply::MaterialShowcaseSupply(rocks::Allocator& allocator) noexcept
    : entries_(allocator) {
}

rocks::Result<void>
MaterialShowcaseSupply::SetMaterials(rocks::Span<const rocks::AssetId> materials) noexcept {
    entries_.Clear();
    counts_ = {};
    judged_ = false;
    settled_ = false;
    settledFrame_ = 0;
    for (const rocks::AssetId& material : materials) {
        if (material.IsNull()) {
            continue;
        }

        bool seen = false;
        for (const Entry& entry : entries_) {
            seen |= entry.material == material;
        }

        if (seen) {
            continue;
        }

        if (!entries_.TryEmplaceBack(Entry{material})) {
            entries_.Clear();
            return rocks::Result<void>::Failure(rocks::ErrorCode::OutOfMemory);
        }
    }

    return rocks::Result<void>::Success();
}

bool MaterialShowcaseSupply::Update(const rocks::RenderSceneConnection& connection,
                                    const rocks::render::EngineShaderHost& host, bool sourceBusy,
                                    rocks::uint64 frame) noexcept {
    const rocks::render::ProjectBundlePublication& published = host.ProjectBundles();
    // 형식·목록을 따로 읽으므로 앞뒤 세대가 다르면 이번 프레임은 판정하지 않는다
    // (JudgeRenderSceneShaderReadiness와 같다).
    const rocks::uint64 generation = published.Generation();
    if (published.Source() != rocks::render::ProjectBundleSource::Provider) {
        return false;
    }

    char format[rocks::shader::MaxShaderFormatIdBytes];
    published.CopyFormatId(format);
    const rocks::StringView formatId(format);
    const rocks::render::ShaderProvider* provider = host.Provider();
    ShowcaseSupplyCounts counts;
    for (Entry& entry : entries_) {
        const SupplyVerdict verdict =
            JudgeShowcaseMaterial(connection, published, provider, formatId, entry.material);
        entry.state = verdict.state;
        entry.reason = verdict.reason;
        switch (verdict.state) {
        case ShowcaseSupplyState::Loading:
            ++counts.loading;
            break;
        case ShowcaseSupplyState::Compiling:
            ++counts.compiling;
            break;
        case ShowcaseSupplyState::Supplied:
            ++counts.supplied;
            break;
        case ShowcaseSupplyState::Failed:
            ++counts.failed;
            break;
        }
    }

    if (published.Generation() != generation) {
        return false;
    }

    for (Entry& entry : entries_) {
        if (entry.state != ShowcaseSupplyState::Failed || entry.failureLogged) {
            continue;
        }

        entry.failureLogged = true;
        rocks::Log::Error(LogShowcaseSupply, "Material {Asset} has no supplied shaders ({Reason})",
                          entry.material, entry.reason);
    }

    if (!judged_ || counts != counts_) {
        rocks::Log::Info(LogShowcaseSupply,
                         "Material showcase supply at frame {Frame}: {Supplied}/{Total} supplied, "
                         "{Compiling} compiling, {Loading} loading, {Failed} failed",
                         frame, counts.supplied, entries_.Size(), counts.compiling, counts.loading,
                         counts.failed);
    }

    judged_ = true;
    counts_ = counts;
    if (!settled_ && counts.loading == 0 && counts.compiling == 0 && !sourceBusy) {
        settled_ = true;
        settledFrame_ = frame;
        rocks::Log::Info(LogShowcaseSupply,
                         "Material showcase supply settled at frame {Frame}: {Supplied} supplied, "
                         "{Failed} failed",
                         frame, counts.supplied, counts.failed);
    }

    return true;
}

} // namespace sandbox
