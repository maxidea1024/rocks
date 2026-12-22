#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAdopt.h>
#include <World/World.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellSelection.h>
#include <WorldStreaming/StreamingCellSource.h>
#include <WorldStreaming/StreamingCellState.h>
#include <WorldStreaming/WorldStreamingStats.h>

namespace rocks::detail {

// 한 맵의 셀마다 지금 상태를 갖고, 판정이 바라는 상태로 옮긴다(Docs/Design/WorldStreaming 4.4.3절).
// 무엇을 바라는지는 모른다. source와 cells는 Stop·Abandon까지 부르는 쪽이 살려 둔다.
class StreamingCellTable {
public:
    StreamingCellTable(Allocator& allocator, WorldStreamingStats& stats) noexcept;

    // 셀을 모두 Unloaded로 시작한다. 오류는 할당 실패뿐이다.
    Result<void> Start(StreamingCellSource& source, Span<const StreamingCellInfo> cells) noexcept;

    // 준비를 모두 거두고 준비한 셀을 놓는다. Stop은 편입한 셀도 내린다.
    void Stop(World& world) noexcept;
    void Abandon() noexcept;

    // 바라지 않는 셀을 놓는다. 편입한 셀을 준비 상태로 낮출 때는 새로 준비한다.
    void Release(World& world, const StreamingCellSelection& wanted) noexcept;

    // 바라는 순서대로 준비를 건다. 걸린 준비가 maxLoading이 되면 멈춘다(0이면 한도 없음).
    void Prepare(const StreamingCellSelection& wanted, uint32 maxLoading) noexcept;

    // 걸린 준비의 우선순위를 새 판정에 맞춘다.
    void UpdatePriorities(const StreamingCellSelection& wanted) noexcept;

    // 끝난 준비를 받는다.
    void Collect() noexcept;

    // 편입을 바라는 준비된 셀이 있는지다.
    bool HasAdoptable(World& world, const StreamingCellSelection& wanted) noexcept;

    // 편입에 쓰는 시간이다.
    struct AdoptBudget {
        // 0이면 하나만 편입한다. limited가 거짓이면 보지 않는다.
        uint64 nanoseconds = 0;
        bool limited = false;
        uint64 (*clock)(void* context) noexcept = nullptr;
        void* clockContext = nullptr;
    };

    // 준비된 셀을 바라는 순서대로 편입한다. 한도를 넘기 전까지 적어도 하나는 편입한다. 편입 중에
    // cancelled가 참이 되면 멈춘다.
    void Adopt(World& world, const StreamingCellSelection& wanted, const AdoptBudget& budget,
               const bool& cancelled) noexcept;

    // 준비 중이거나 준비한 셀을 모두 Unloaded로 되돌린다. 그런 셀이 있었으면 참이다.
    bool DropAllPrepared() noexcept;

    // 레벨 알림이다. 편입하는 셀의 Level을 적고, 밖에서 내린 셀 Level은 놓는다.
    void OnLevelChanged(World& world, ObjectHandle level, LevelChange change) noexcept;

    StreamingCellState State(uint32 cell) const noexcept;
    ErrorCode Error(uint32 cell) const noexcept;
    ObjectHandle Level(uint32 cell) const noexcept;

private:
    static constexpr uint32 NoCell = NumericLimits<uint32>::Max();

    struct Cell {
        StreamingCellState state = StreamingCellState::Unloaded;
        ErrorCode error = ErrorCode::None;
        // tracked_에 있는지다.
        bool tracked = false;
        ObjectHandle level{};
        // 파괴를 요청했고 아직 World에서 정리되지 않은 이 셀의 옛 Level이다.
        ObjectHandle leaving{};
    };

    // 준비를 마친 셀이다. PreparedLevel은 커서 상태 표에 두지 않는다.
    struct PreparedCell {
        PreparedCell(uint32 preparedCell, PreparedLevel&& preparedLevel) noexcept
            : cell(preparedCell), level(Move(preparedLevel)) {
        }

        uint32 cell;
        PreparedLevel level;
    };

    static LoadPriority PriorityOf(const StreamingCellDemand& demand) noexcept;
    void StartCell(uint32 cell, LoadPriority priority) noexcept;
    void Fail(uint32 cell, ErrorCode error, const char* step) noexcept;
    // cell의 준비를 거두거나 준비한 것을 놓는다.
    void DropPrepared(uint32 cell) noexcept;
    void RemoveLevel(World& world, uint32 cell) noexcept;
    // 이 셀이나 앞 맵의 옛 Level이 아직 World에 있어 편입할 수 없는지다.
    bool WaitsForOldLevel(World& world, uint32 cell) noexcept;
    void AdoptCell(World& world, uint32 cell) noexcept;

    StreamingCellSource* source_ = nullptr;
    WorldStreamingStats& stats_;
    Span<const StreamingCellInfo> infos_;
    Array<Cell> cells_;
    // Unloaded가 아닌 셀의 번호다. 상태가 Unloaded가 된 것은 다음 Release가 뺀다.
    Array<uint32> tracked_;
    Array<PreparedCell> prepared_;
    uint32 loading_ = 0;
    // 편입하고 있는 셀이다.
    uint32 adopting_ = NoCell;
    // 앞 맵이 내린 셀 Level이 World에 남아 있을 수 있다.
    bool earlierLevels_ = false;
};

} // namespace rocks::detail
