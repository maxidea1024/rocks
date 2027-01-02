#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/World.h>
#include <WorldStreaming/StreamingCellSource.h>

namespace rocks::editor {

// Tryout 레벨의 셀을 메모리에서 준비한다(Docs/Design/WorldStreaming 4.12절 — UE PIE의 셀
// 스트리밍). 셀 본문은 Tryout을 시작할 때 떠 둔 것이라 그 뒤의 편집이 섞이지 않는다.
//
// 걸린 셀은 다음 World 프레임부터 한 프레임에 하나씩, 우선순위와 건 순서대로 해석한다. worker와
// 시계를 쓰지 않으므로 같은 입력이면 늘 같은 프레임에 끝난다. 스크립트를 다시 읽으면 클래스가 바뀔
// 수 있어 다음 준비 전에 셀 본문을 다시 뜬다.
class TryoutCellSource final : public StreamingCellSource {
public:
    // 시험이 직접 만들도록 내보낸다. world와 body는 이 객체보다 오래 산다. 오류: World listener
    // 달기 오류, 할당 실패.
    ROCKS_EDITORBACKEND_API static Result<UniquePtr<StreamingCellSource>>
    Create(Allocator& allocator, World& world, const TryoutLevelBody& body,
           TryoutLevelCells&& cells) noexcept;

    TryoutCellSource(Allocator& allocator, World& world, const TryoutLevelBody& body,
                     TryoutLevelCells&& cells) noexcept;
    ~TryoutCellSource() override;
    TryoutCellSource(const TryoutCellSource&) = delete;
    TryoutCellSource& operator=(const TryoutCellSource&) = delete;

    Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept override;
    Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept override;
    Result<Array<StreamingGrid>> MakeHlodGrids(Allocator& allocator) noexcept override;
    Optional<Color> DebugLayerColor(uint16 layer) const noexcept override;
    Result<void> StartPrepare(uint32 cell, LoadPriority priority) noexcept override;
    void SetPreparePriority(uint32 cell, LoadPriority priority) noexcept override;
    void CancelPrepare(uint32 cell) noexcept override;
    bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept override;
    Result<void> FinishPrepare(uint32 cell) noexcept override;

    // 프레임마다 한 셀이라 시간 한도를 보지 않는다.
    void SetPrepareBudget(uint64 nanoseconds) noexcept override {
        (void)nanoseconds;
    }

    // 늘 0이다. 잰 시간을 주면 편입 몫이 달라져 결과가 기계 속도를 따른다.
    uint64 LastPrepareNanoseconds() const noexcept override {
        return 0;
    }

private:
    // 걸린 준비 하나다. pending_은 건 순서다.
    struct Pending {
        uint32 cell = 0;
        LoadPriority priority = LoadPriority::Normal;
        // 건 World 프레임이다. 이 프레임에는 해석하지 않는다.
        uint64 frame = 0;
        Optional<Result<PreparedLevel>> result;
    };

    static bool OnRegenerationPrepare(void* owner, World& world) noexcept;

    // cell의 준비다(없으면 pending_.Size()).
    usize Find(uint32 cell) const noexcept;
    // frame에 해석할 준비다(없으면 pending_.Size()).
    usize Next(uint64 frame) const noexcept;
    Result<PreparedLevel> Prepare(uint32 cell) noexcept;

    Allocator& allocator_;
    World& world_;
    const TryoutLevelBody& body_;
    TryoutLevelCells cells_;
    Array<Pending> pending_;
    // 마지막으로 셀을 해석한 World 프레임이다.
    uint64 preparedFrame_ = NumericLimits<uint64>::Max();
    // 스크립트를 다시 읽어 셀 본문이 낡았을 수 있다.
    bool stale_ = false;
    // 다시 뜨지 못했으면 그 오류다. 다음에 스크립트를 다시 읽을 때까지 셀은 이 오류로 실패한다.
    ErrorCode refreshError_ = ErrorCode::None;
};

} // namespace rocks::editor
