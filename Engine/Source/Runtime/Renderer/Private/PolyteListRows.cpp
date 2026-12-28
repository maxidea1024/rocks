#include <Renderer/PolyteListRows.h>

#include <Core/Algorithms.h>
#include <Renderer/GpuScene.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderScene.h>
#include <Shared/PolyteCullLayout.h>

#include "RowInstances.h"

namespace rocks::render {

namespace polyte_list_rows_file {

// Polyte로 그리는 장면 행과, 그 후보의 플래그, 후보가 들어갈 view의 스텐실이다.
struct ListRow {
    uint32 sceneRow = 0;
    // 그리는 인스턴스 수다.
    uint32 count = 0;
    uint32 flags = 0;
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
                                  const DrawRows& rows, PolyteListUse use, Array<uint32>& meshRows,
                                  PolyteListRows& out) noexcept {
    meshRows.Clear();
    Array<ListRow> found(out.candidates.GetAllocator());
    for (const uint32 row : rows.rows) {
        // 고를 수 없는 물체는 Polyte로도 보통 메시로도 집기에 그리지 않는다(Renderer 49.5절).
        if (use == PolyteListUse::HitProxy &&
            (scene.Flags(row) & RenderInstanceEditorUnpickable) != 0) {
            continue;
        }

        const bool wanted = use != PolyteListUse::CustomDepth || scene.CustomDepth(row).enabled;
        if (!wanted || !source.Draws(row)) {
            if (auto pushed = meshRows.TryPushBack(row); !pushed) {
                return pushed;
            }

            continue;
        }

        const RowInstances drawn(scene, source.GetGpuScene(), rows.instances, row, 0, false);
        ListRow entry;
        entry.sceneRow = row;
        entry.count = drawn.Count(InstanceFacing::Any);
        if (entry.count == 0) {
            // 묶음의 인스턴스가 모두 화면이나 거리 밖이다. 그릴 것이 없으면 view도 없다.
            continue;
        }

        if (scene.HasUnboundedWorldOffset(row)) {
            entry.flags |= polyte_layout::PolyteAlwaysVisible;
        }

        // 보통 메시의 선택 깊이도 컬하지 않는다.
        if (use == PolyteListUse::EditorSelection) {
            entry.flags |= polyte_layout::PolyteDrawsTwoSided;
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
            const ListRow& entry = found[end];
            usedBins.Add(source.BinsOf(entry.sceneRow));
            const RowInstances drawn(scene, source.GetGpuScene(), rows.instances, entry.sceneRow, 0,
                                     false);
            if (auto reserved =
                    out.candidates.TryEnsureCapacity(out.candidates.Size() + entry.count);
                !reserved) {
                return reserved;
            }

            drawn.ForEach([&](uint32 gpuRow, bool) noexcept {
                (void)out.candidates.TryPushBack(PolyteCullCandidate{gpuRow | entry.flags, number});
            });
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
