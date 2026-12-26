#include <Renderer/PolyteListRows.h>

#include <Core/Algorithms.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace polyte_list_rows_file {

// 후보와 그것이 들어갈 view의 스텐실이다.
struct ListRow {
    uint32 sceneRow = 0;
    uint32 candidate = 0;
    uint8 stencilValue = 0;
    RenderStencilMask stencilMask = RenderStencilMask::Default;

    bool SharesView(const ListRow& other) const noexcept {
        return stencilValue == other.stencilValue && stencilMask == other.stencilMask;
    }
};

bool ComesBefore(const ListRow& left, const ListRow& right) noexcept {
    if (left.stencilMask != right.stencilMask) {
        return left.stencilMask < right.stencilMask;
    }

    return left.stencilValue != right.stencilValue ? left.stencilValue < right.stencilValue
                                                   : left.sceneRow < right.sceneRow;
}

} // namespace polyte_list_rows_file

using namespace polyte_list_rows_file;

Result<void> AppendPolyteListRows(const PolyteRowSource& source, const RenderScene& scene,
                                  Span<const uint32> rows, PolyteListUse use,
                                  Array<uint32>& meshRows, PolyteListRows& out) noexcept {
    meshRows.Clear();
    Array<ListRow> found(out.candidates.GetAllocator());
    for (const uint32 row : rows) {
        // 고를 수 없는 물체는 Polyte로도 보통 메시로도 집기에 그리지 않는다(Renderer 49.5절).
        if (use == PolyteListUse::HitProxy &&
            (scene.Flags(row) & RenderInstanceEditorUnpickable) != 0) {
            continue;
        }

        const bool wanted = use != PolyteListUse::CustomDepth || scene.CustomDepth(row).enabled;
        ListRow entry;
        entry.candidate = wanted ? source.GpuRowOf(row) : NoGpuSceneRow;
        if (entry.candidate == NoGpuSceneRow) {
            if (auto pushed = meshRows.TryPushBack(row); !pushed) {
                return pushed;
            }

            continue;
        }

        entry.sceneRow = row;
        if (scene.HasUnboundedWorldOffset(row)) {
            entry.candidate |= polyte_layout::PolyteAlwaysVisible;
        }

        // 보통 메시의 선택 깊이도 컬하지 않는다.
        if (use == PolyteListUse::EditorSelection) {
            entry.candidate |= polyte_layout::PolyteDrawsTwoSided;
        }

        if (use == PolyteListUse::CustomDepth) {
            entry.stencilValue = scene.CustomDepth(row).stencilValue;
            entry.stencilMask = scene.CustomDepth(row).stencilMask;
        }

        if (auto pushed = found.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    if (found.IsEmpty()) {
        return Result<void>::Success();
    }

    algo::Sort(found.View(), &ComesBefore);
    PolyteBinSet usedBins(out.bins.GetAllocator());
    for (usize begin = 0; begin < found.Size();) {
        PolyteListView view;
        view.use = use;
        view.stencilValue = found[begin].stencilValue;
        view.stencilMask = found[begin].stencilMask;
        view.binOffset = static_cast<uint32>(out.bins.Size());
        if (auto reset = usedBins.Reset(source.Bins()); !reset) {
            return reset;
        }

        const uint32 number = static_cast<uint32>(out.views.Size());
        usize end = begin;
        for (; end < found.Size() && found[end].SharesView(found[begin]); ++end) {
            usedBins.Add(source.BinsOf(found[end].sceneRow));
            if (auto pushed =
                    out.candidates.TryPushBack(PolyteCullCandidate{found[end].candidate, number});
                !pushed) {
                return pushed;
            }
        }

        if (auto collected = usedBins.AppendTo(source.Bins(), out.bins); !collected) {
            return collected;
        }

        view.binCount = static_cast<uint32>(out.bins.Size()) - view.binOffset;
        if (auto pushed = out.views.TryPushBack(view); !pushed) {
            return pushed;
        }

        begin = end;
    }

    return Result<void>::Success();
}

} // namespace rocks::render
