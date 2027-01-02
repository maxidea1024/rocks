#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <World/Streaming/StreamingGrid.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingVolume.h>

namespace rocks {

// 한 레벨의 셀 표와, 범위에 닿는 셀을 빨리 찾는 색인이다(Docs/Design/WorldStreaming 4.4.2절).
// 격자의 단계마다 셀 내용 상자가 닿는 칸에 셀을 적어 둔다. 만든 뒤에는 바뀌지 않는다.
class ROCKS_WORLDSTREAMING_API StreamingCellIndex {
public:
    explicit StreamingCellIndex(Allocator& allocator) noexcept;

    // cells로 색인을 만든다. 앞서 만든 것은 버린다. mainGridName은 주 격자의 이름이다(설정이 이름을
    // 비웠으면 DefaultStreamingGridName의 Name).
    //
    // hlodGrids는 HLOD 셀의 격자이고 설정의 격자 뒤에 이어진다(Docs/Design/Hlod 5.3절).
    //
    // 오류: 셀 표가 설정과 맞지 않으면 Error 로그 뒤 CorruptData다 — 격자·층 번호가 범위 밖,
    // 층 번호가 오름차순이 아님, 상자가 유효하지 않음, 단계가 MaxStreamingCellLevel을 넘거나 공간
    // 밖 셀의 단계가 NonSpatialHierarchyLevel이 아님, 이름이 겹침, HLOD 셀이 HLOD 격자 밖에 있거나
    // 보통 셀이 HLOD 격자에 있음, 소스 셀이 없거나 entity 순이 아니거나 자기 앞의 셀이 아님, HLOD
    // 격자의 이름이나 크기가 유효하지 않음. 할당 실패는 그대로. 실패하면 색인은 빈다.
    //
    // 사용 예:
    //   StreamingCellIndex index(allocator);
    //   if (auto built = index.Build(settings.streaming, mainName, Move(cells)); !built) { ... }
    Result<void> Build(const WorldStreamingSettings& settings, Name mainGridName,
                       Array<StreamingCellInfo> cells,
                       Span<const StreamingGrid> hlodGrids = {}) noexcept;

    void Clear() noexcept;

    Span<const StreamingCellInfo> Cells() const noexcept {
        return cells_.View();
    }

    // 위치와 무관한 셀의 번호다(오름차순).
    Span<const uint32> NonSpatialCells() const noexcept {
        return nonSpatial_.View();
    }

    uint32 GridCount() const noexcept {
        return static_cast<uint32>(grids_.Size());
    }

    // index 격자다. 주 격자도 이름이 차 있다. index는 GridCount()보다 작아야 한다.
    const StreamingGrid& Grid(uint32 index) const noexcept {
        return grids_[index];
    }

    // grid의 공간 셀 가운데 내용 상자가 volume과 만나는 것의 번호를 out 끝에 더한다. 셀마다 한 번씩
    // 더하고 순서는 정하지 않는다. grid는 GridCount()보다 작아야 한다. 오류는 할당 실패뿐이다.
    Result<void> FindCells(uint32 grid, const StreamingVolume& volume,
                           Array<uint32>& out) const noexcept;

    // 이보다 높이 뜬 자리는 그 셀 위에 선 것으로 보지 않는다(cm). 점프와 계단이 넘지 않는 높이다.
    static constexpr double MaxHeightAboveCell = 1'000.0;

    // place에 선 것의 바닥이 있을 수 있는 주 격자의 공간 셀을 out 끝에 더한다. 내용 상자의 가로
    // 범위에 드는 것이다. 3D 격자면 상자의 바닥보다 낮거나 MaxHeightAboveCell보다 높이 뜬 자리의
    // 것은 뺀다. 만든 것이 없으면 아무것도 더하지 않는다. place는 유한해야 한다. 오류는 할당
    // 실패뿐이고, 그때는 더한 것을 모두 뺀다.
    Result<void> FindCellsUnder(const Vec3d& place, Array<uint32>& out) const noexcept;

private:
    struct Tile {
        int64 x = 0;
        int64 y = 0;
        int64 z = 0;
    };

    // 공간 셀 하나와 내용 상자가 닿는 칸 범위다. (격자, 단계, 셀 번호) 순이다.
    struct Slot {
        uint32 cell = 0;
        Tile min;
        Tile max;
        // 참이면 닿는 칸이 너무 많아 칸에 적지 않고 늘 훑는다.
        bool wide = false;
    };

    // 칸 하나에 적힌 셀이다. 단계 안에서 (z, y, x, slot) 순이다.
    struct Entry {
        Tile tile;
        uint32 slot = 0;
    };

    // 격자 하나의 단계 하나다.
    struct Level {
        uint32 grid = 0;
        double tileSize = 0.0;
        Vec3d origin{};
        uint32 firstSlot = 0;
        uint32 slotCount = 0;
        uint32 firstEntry = 0;
        uint32 entryCount = 0;
        // 넓은 셀의 slot은 앞쪽에 모여 있지 않으므로 수만 센다.
        uint32 wideCount = 0;
        // 칸에 적은 셀이 닿는 칸 범위다(entryCount가 0이면 뜻이 없다).
        Tile min;
        Tile max;
    };

    static Tile TileAt(const Level& level, const Vec3d& position) noexcept;
    static bool EntryLess(const Entry& left, const Entry& right) noexcept;
    Result<void> Check(const WorldStreamingSettings& settings, usize gridCount) const noexcept;
    Result<void> CheckNames() const noexcept;
    Result<void> BuildLevels() noexcept;
    Result<void> AddEntries(Level& level) noexcept;
    Result<void> ScanSlots(const Level& level, const StreamingVolume& volume, bool wideOnly,
                           Array<uint32>& out) const noexcept;
    Result<void> VisitTiles(const Level& level, const Tile& low, const Tile& high,
                            const StreamingVolume& volume, Array<uint32>& out) const noexcept;
    Result<void> AddIfHit(uint32 slot, const StreamingVolume& volume,
                          Array<uint32>& out) const noexcept;

    Array<StreamingGrid> grids_;
    Array<StreamingCellInfo> cells_;
    Array<uint32> nonSpatial_;
    Array<Slot> slots_;
    Array<Entry> entries_;
    Array<Level> levels_;
};

} // namespace rocks
