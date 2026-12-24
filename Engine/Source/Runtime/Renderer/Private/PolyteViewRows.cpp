#include <Renderer/PolyteViewRows.h>

#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererPolyte.h>
#include <Renderer/TerrainLod.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace polyte_view_rows_file {

bool IsPolyteRow(const PolyteViewRowsInputs& inputs, const PolyteSectionTable& sections,
                 uint32 row) noexcept {
    const RenderScene& scene = *inputs.scene;
    const uint32 flags = scene.Flags(row);
    const uint32 mesh = PolyteRowOf(scene, row, *inputs.meshes);
    const uint32 gpuRow = inputs.gpuScene->GpuRowOf(row);
    const bool masked = scene.PolyteMaterialsOf(row) == PolyteMaterials::Masked;
    return mesh != NoPolyteMesh && (flags & RenderInstanceNoMainPass) == 0 &&
           sections.IsDrawable(row) &&
           (!masked || inputs.polyte->Settings().allowMasked ||
            (flags & RenderInstancePolyteForceMasked) != 0) &&
           gpuRow != NoGpuSceneRow && gpuRow <= polyte_layout::PolyteRowMask &&
           inputs.polyte->Streaming().IsReady(mesh);
}

// 보통 메시의 velocity 묶음과 같은 판정이다(AppendInstanceBatches).
bool WritesVelocity(const PolyteViewRowsInputs& inputs, uint32 row) noexcept {
    if (!inputs.velocity || !HasInstanceVelocity(*inputs.scene, row)) {
        return false;
    }

    const InstanceScreenSizeLimit* limit = inputs.sizeLimit;
    if (limit == nullptr) {
        return true;
    }

    const BoxSphereBounds<double>& bounds = inputs.scene->WorldBounds(row);
    return ComputeBoundsScreenRadiusSquared(bounds.origin, bounds.sphereRadius, limit->viewOrigin,
                                            limit->viewToClip) >= limit->minScreenRadiusSquared;
}

// used는 번호마다 1 bit다.
constexpr uint32 BinWordBits = 32;

void MarkBins(Span<const uint32> bins, Array<uint32>& used) noexcept {
    for (const uint32 bin : bins) {
        used[bin / BinWordBits] |= 1u << (bin % BinWordBits);
    }
}

// bin 0은 base pass에 그리지 않는 섹션이라 뺀다.
Result<void> CollectBins(const PolyteShadingBinTable& table, Span<const uint32> used,
                         Array<PolyteShadingBin>& out) noexcept {
    for (uint32 number = 1; number < table.NumberLimit(); ++number) {
        if ((used[number / BinWordBits] >> (number % BinWordBits) & 1u) == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(PolyteShadingBin{number, table.KeyOf(number)}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace polyte_view_rows_file

using namespace polyte_view_rows_file;

Result<void> SplitPolyteRows(const PolyteViewRowsInputs& inputs, PolyteViewRows& out) noexcept {
    out.Clear();
    const PolyteSectionTable* sections = inputs.polyte->FindSections(inputs.scene->Id());
    const bool active = inputs.polyte->IsActive() && sections != nullptr;
    if (auto reserved = out.meshRows.TryEnsureCapacity(inputs.visibleRows.Size()); !reserved) {
        return reserved;
    }

    Array<uint32> usedBins(out.bins.GetAllocator());
    if (active) {
        const usize words = sections->Bins().NumberLimit() / BinWordBits + 1;
        if (auto resized = usedBins.TryResize(words); !resized) {
            return resized;
        }
    }

    for (const uint32 row : inputs.visibleRows) {
        if (!active || !IsPolyteRow(inputs, *sections, row)) {
            (void)out.meshRows.TryPushBack(row);
            continue;
        }

        PolyteCullCandidate candidate;
        candidate.row = inputs.gpuScene->GpuRowOf(row);
        if (inputs.scene->OcclusionExempt(row)) {
            candidate.row |= polyte_layout::PolyteAlwaysVisible;
        }

        if (WritesVelocity(inputs, row)) {
            candidate.row |= polyte_layout::PolyteWritesVelocity;
            out.writesVelocity = true;
        }

        if (auto pushed = out.candidates.TryPushBack(candidate); !pushed) {
            out.Clear();
            return pushed;
        }

        MarkBins(sections->BinsOf(row), usedBins);
    }

    if (active) {
        if (auto collected = CollectBins(sections->Bins(), usedBins.View(), out.bins); !collected) {
            out.Clear();
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
