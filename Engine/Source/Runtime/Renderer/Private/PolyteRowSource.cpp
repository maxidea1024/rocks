#include <Renderer/PolyteRowSource.h>

#include <RenderData/SceneChangeList.h>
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

bool PolyteRowSource::HasAllGpuRows(uint32 sceneRow) const noexcept {
    return gpuScene_->HasAllRows(*scene_, sceneRow);
}

bool PolyteRowSource::Draws(uint32 sceneRow) const noexcept {
    return FallbackReasonOf(sceneRow) == PolyteFallbackReason::None;
}

bool PolyteRowSource::HasUsableGpuRows(uint32 sceneRow) const noexcept {
    if (scene_->InstanceGroup(sceneRow) != nullptr) {
        const ElementRange rows = gpuScene_->GroupRowsOf(sceneRow);
        return rows.count != 0 && rows.first + (rows.count - 1) <= polyte_layout::PolyteRowMask;
    }

    // NoGpuSceneRow는 PolyteRowMask보다 크다.
    return gpuScene_->GpuRowOf(sceneRow) <= polyte_layout::PolyteRowMask;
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

    if (!sections_->IsDrawable(sceneRow) || !HasUsableGpuRows(sceneRow)) {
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
    if (!IsPolyteKind(scene_->Kind(sceneRow))) {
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

    return PolyteFallbackReason::Material;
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
