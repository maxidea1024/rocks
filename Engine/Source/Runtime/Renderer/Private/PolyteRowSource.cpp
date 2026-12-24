#include <Renderer/PolyteRowSource.h>

#include <Renderer/GpuScene.h>
#include <Renderer/PolyteSectionTable.h>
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
    if (sections_ == nullptr || !sections_->IsDrawable(sceneRow)) {
        return NoGpuSceneRow;
    }

    const uint32 mesh = PolyteRowOf(*scene_, sceneRow, *meshes_);
    if (mesh == NoPolyteMesh || !polyte_->Streaming().IsReady(mesh)) {
        return NoGpuSceneRow;
    }

    const bool masked = scene_->PolyteMaterialsOf(sceneRow) == PolyteMaterials::Masked;
    const bool allowed = !masked || polyte_->Settings().allowMasked ||
                         (scene_->Flags(sceneRow) & RenderInstancePolyteForceMasked) != 0;
    const uint32 gpuRow = gpuScene_->GpuRowOf(sceneRow);
    return allowed && gpuRow != NoGpuSceneRow && gpuRow <= polyte_layout::PolyteRowMask
               ? gpuRow
               : NoGpuSceneRow;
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
