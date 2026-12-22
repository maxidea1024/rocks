#pragma once

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/StreamingCellSelection.h>

// 셀 표를 손으로 만드는 시험 도구다(StreamingCellIndexTests·StreamingCellSelectionTests).
namespace rocks::streaming_cell_test {

// 주 격자는 셀 한 변 1000 cm, 로드 범위 2000 cm인 2D 격자다.
inline constexpr int32 CellSize = 1000;
inline constexpr int32 LoadingRange = 2000;
inline constexpr uint32 MainGrid = 0;
// 이름이 Detail이고 높이도 보는 둘째 격자다.
inline constexpr uint32 DetailGrid = 1;

struct CellTable {
    CellTable() noexcept
        : names(allocator), settings(allocator), cells(allocator), index(allocator),
          layerTargets(allocator), selection(allocator) {
        if (!names.Initialize()) {
            return;
        }

        main = NameOf(DefaultStreamingGridName);
        StreamingGrid detail;
        detail.name = NameOf("Detail");
        detail.is2D = false;
        settings.mainGrid = detail;
        settings.mainGrid.name = Name{};
        settings.mainGrid.is2D = true;
        settings.mainGrid.cellSize = CellSize;
        settings.mainGrid.loadingRange = LoadingRange;
        detail.cellSize = CellSize;
        detail.loadingRange = LoadingRange;
        ready = settings.additionalGrids.TryPushBack(detail).IsOk();
    }

    ~CellTable() {
        CHECK(names.Shutdown().IsOk());
    }

    Name NameOf(StringView text) noexcept {
        auto made = names.TryIntern(text);
        CHECK(made);
        return made ? made.Value() : Name{};
    }

    // 내용 상자가 bounds인 공간 셀을 더한다. 셀 번호는 더한 순서다.
    StreamingCellInfo& Add(const Box<double>& bounds, uint8 level = 0,
                           uint32 grid = MainGrid) noexcept {
        StreamingCellInfo cell(allocator);
        // 이름은 서로 다르기만 하면 된다(c, cc, ccc ...).
        for (usize count = 0; count <= cells.Size(); ++count) {
            CHECK(cell.name.TryAppend("c"));
        }

        cell.grid = static_cast<uint16>(grid);
        cell.hierarchyLevel = level;
        cell.cellBounds = bounds;
        cell.contentBounds = bounds;
        auto added = cells.TryEmplaceBack(Move(cell));
        CHECK(added);
        return *added.Value();
    }

    // x에서 시작하는 100 cm 상자의 셀이다.
    StreamingCellInfo& AddAt(double x, double y = 0.0, double z = 0.0, uint8 level = 0,
                             uint32 grid = MainGrid) noexcept {
        return Add(Box<double>(Vec3d(x, y, z), Vec3d(x + 100.0, y + 100.0, z + 100.0)), level,
                   grid);
    }

    StreamingCellInfo& AddNonSpatial() noexcept {
        StreamingCellInfo& cell = AddAt(0.0);
        cell.spatial = false;
        cell.hierarchyLevel = NonSpatialHierarchyLevel;
        return cell;
    }

    // 더한 셀로 색인을 만든다. 셀 표는 색인으로 옮겨 간다.
    Result<void> Build() noexcept {
        layerTargets.Clear();
        for (usize count = 0; count < cells.Size(); ++count) {
            if (auto added = layerTargets.TryPushBack(StreamingCellTarget::Activated); !added) {
                return added;
            }
        }

        return index.Build(settings, main, Move(cells));
    }

    StreamingSource SourceAt(double x, double y = 0.0, double z = 0.0) noexcept {
        StreamingSource source(allocator);
        source.location = Vec3d(x, y, z);
        return source;
    }

    Result<void> Select(Span<const StreamingSource> sources) noexcept {
        return selection.Select(index, sources, layerTargets.View());
    }

    Result<void> Select(const StreamingSource& source) noexcept {
        return Select(Span<const StreamingSource>(&source, 1));
    }

    StreamingCellTarget TargetOf(uint32 cell) const noexcept {
        return selection.Demands()[cell].target;
    }

    template <usize Count>
    bool OrderIs(const uint32 (&expected)[Count]) const noexcept {
        const Span<const uint32> order = selection.Order();
        if (order.Size() != Count) {
            return false;
        }

        for (usize at = 0; at < Count; ++at) {
            if (order[at] != expected[at]) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    WorldStreamingSettings settings;
    Array<StreamingCellInfo> cells;
    StreamingCellIndex index;
    Array<StreamingCellTarget> layerTargets;
    StreamingCellSelection selection;
    Name main;
    bool ready = false;
};

} // namespace rocks::streaming_cell_test
