#include <Renderer/PolyteRowSource.h>

#include <Renderer/GpuScene.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererPolyte.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 PolyteBinWordBits = 32;

} // namespace

PolyteRowSource::PolyteRowSource(const RenderScene& scene, const GpuScene& gpuScene,
                                 const RenderMeshTable& meshes,
                                 const RendererPolyte& polyte) noexcept
    : scene_(&scene), gpuScene_(&gpuScene), meshes_(&meshes), polyte_(&polyte) {
    if (polyte.IsActive()) {
        sections_ = polyte.FindSections(scene.Id());
    }
}

uint32 PolyteRowSource::GpuRowOf(uint32 sceneRow) const noexcept {
    return FallbackReasonOf(sceneRow) == PolyteFallbackReason::None ? gpuScene_->GpuRowOf(sceneRow)
                                                                    : NoGpuSceneRow;
}

PolyteFallbackReason PolyteRowSource::FallbackReasonOf(uint32 sceneRow) const noexcept {
    if (sections_ == nullptr) {
        return PolyteFallbackReason::Off;
    }

    const uint32 mesh = PolyteRowOf(*scene_, sceneRow, *meshes_);
    if (mesh == NoPolyteMesh) {
        return UnusableReasonOf(sceneRow);
    }

    if (scene_->Kind(sceneRow) == RenderInstanceKind::SkinnedMesh &&
        !polyte_->Settings().allowSkinned) {
        return PolyteFallbackReason::Skinned;
    }

    const uint32 gpuRow = gpuScene_->GpuRowOf(sceneRow);
    if (!sections_->IsDrawable(sceneRow) || gpuRow == NoGpuSceneRow ||
        gpuRow > polyte_layout::PolyteRowMask) {
        return PolyteFallbackReason::Shaders;
    }

    if (!polyte_->Streaming().IsReady(mesh)) {
        return PolyteFallbackReason::NotLoaded;
    }

    const bool masked = scene_->PolyteMaterialsOf(sceneRow) == PolyteMaterials::Masked;
    const bool allowed = !masked || polyte_->Settings().allowMasked ||
                         (scene_->Flags(sceneRow) & RenderInstancePolyteForceMasked) != 0;
    return allowed ? PolyteFallbackReason::None : PolyteFallbackReason::Masked;
}

// PolyteRowOf가 행을 주지 않은 까닭이다.
PolyteFallbackReason PolyteRowSource::UnusableReasonOf(uint32 sceneRow) const noexcept {
    if (scene_->Kind(sceneRow) == RenderInstanceKind::Particles) {
        return PolyteFallbackReason::NoData;
    }

    if ((scene_->Flags(sceneRow) & RenderInstanceNoPolyte) != 0) {
        return PolyteFallbackReason::Component;
    }

    // 메시에 데이터가 없으면 머티리얼을 고쳐도 소용없다.
    const RenderMesh* const mesh = meshes_->Find(scene_->Mesh(sceneRow));
    if (mesh == nullptr || mesh->polyteRow == NoPolyteMesh) {
        return PolyteFallbackReason::NoData;
    }

    return scene_->HasLightmap(sceneRow) ? PolyteFallbackReason::Lightmap
                                         : PolyteFallbackReason::Material;
}

uint64 PolyteRowSource::PageRevisionOf(uint32 sceneRow) const noexcept {
    return polyte_->Streaming().RevisionOf(PolyteRowOf(*scene_, sceneRow, *meshes_));
}

Span<const uint32> PolyteRowSource::BinsOf(uint32 sceneRow) const noexcept {
    return sections_->BinsOf(sceneRow);
}

const PolyteShadingBinTable& PolyteRowSource::Bins() const noexcept {
    return sections_->Bins();
}

Result<void> PolyteBinSet::Reset(const PolyteShadingBinTable& table) noexcept {
    words_.Clear();
    return words_.TryResize(table.NumberLimit() / PolyteBinWordBits + 1);
}

void PolyteBinSet::Add(Span<const uint32> bins) noexcept {
    for (const uint32 bin : bins) {
        words_[bin / PolyteBinWordBits] |= 1u << (bin % PolyteBinWordBits);
    }
}

Result<void> PolyteBinSet::AppendTo(const PolyteShadingBinTable& table,
                                    Array<PolyteShadingBin>& out) const noexcept {
    for (uint32 number = 1; number < table.NumberLimit(); ++number) {
        if ((words_[number / PolyteBinWordBits] >> (number % PolyteBinWordBits) & 1u) == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(PolyteShadingBin{number, table.KeyOf(number)}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
