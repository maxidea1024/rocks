#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 렌더러 전역 profile 표의 행 배정이다(Docs/Design/Renderer 32.6.5절 RS9b1b — subsurface profile
// 표와 toon profile 표가 같이 쓴다). id가 가리키는 행, 머티리얼 사용자 수, 바뀐 행을 맡고 profile
// 값은 표가 행 번호로 따로 둔다.
//
// 행 0은 기본 profile이고 id가 없어 지울 수 없다. 추가는 빈 행(1부터)을 다시 쓰고 없으면 끝에
// 붙인다. 사용자가 남은 profile은 지울 수 없다(행 재사용이 다른 profile을 조용히 가리키지 않게).
//
// 사용 예(표의 추가):
//   auto row = rows_.Add(id.slot);
//   if (!row) { return Result<void>::Failure(row.Error()); }
//   values_[row.Value()] = value;
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 기본 profile의 행이다.
inline constexpr uint32 DefaultProfileRow = 0;

class ROCKS_RENDERER_API RenderProfileRows {
public:
    // maxRows는 기본 행을 포함한 행 상한이다(1 이상).
    RenderProfileRows(Allocator& allocator, uint32 maxRows) noexcept;

    RenderProfileRows(const RenderProfileRows&) = delete;
    RenderProfileRows& operator=(const RenderProfileRows&) = delete;

    // 기본 행이 들어 있는가다.
    bool Ready() const noexcept {
        return !used_.IsEmpty();
    }

    // 기본 행이 없으면 넣고 바뀐 행에 적는다. 오류: 할당 실패(그대로).
    Result<void> EnsureDefaultRow() noexcept;

    // id index가 idCount 미만인 profile을 adds개 더 넣을 용량을 확보한다. 오류: 할당 실패(행 배정은
    // 그대로).
    Result<void> Reserve(usize idCount, usize adds) noexcept;

    // reserve할 idCount다. null이거나 RenderIdIndexLimit 이상인 id는 세지 않는다.
    static usize IdCountFor(usize count, SlotHandle id) noexcept;

    // id에 행을 준다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index),
    // AlreadyExists(같은 index가 살아 있음), StaleHandle(그 index의 지난 generation 이하),
    // CapacityExceeded(행이 상한만큼 참), 할당 실패(그대로).
    Result<uint32> Add(SlotHandle id) noexcept;

    // id의 행을 비우고 그 행을 준다. 오류: StaleHandle(살아 있지 않은 id), Busy(사용자가 남음).
    Result<uint32> Remove(SlotHandle id) noexcept;

    bool IsLive(SlotHandle id) const noexcept;

    // 살아 있는 id의 행이다(아니면 Fatal).
    uint32 RowOf(SlotHandle id) const noexcept;

    // 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(SlotHandle id) noexcept;
    void RemoveUser(SlotHandle id) noexcept;

    uint32 UserCount(SlotHandle id) const noexcept;

    // 살아 있는 profile 수다(기본 행 제외).
    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    // 행 수다(쓴 행 가운데 마지막 + 1 — 빈 행 포함).
    uint32 RowCount() const noexcept {
        return static_cast<uint32>(used_.Size());
    }

    bool RowUsed(uint32 row) const noexcept {
        return row < used_.Size() && used_[row];
    }

    // 마지막 ClearChanged 뒤 값이 바뀐 행이다(바뀐 순, 같은 행은 한 번).
    Span<const uint32> Changed() const noexcept {
        return changed_.View();
    }

    // 살아 있는 행의 값을 바꿨음을 적는다(Add·Remove는 스스로 적는다).
    void MarkChanged(uint32 row) noexcept;

    void ClearChanged() noexcept {
        changed_.Clear();
    }

private:
    // 빈 행(1부터 — 없으면 끝)이다. 다 찼으면 maxRows_다.
    uint32 FreeRow() const noexcept;

    uint32 maxRows_;
    Array<uint32> generations_;
    Array<bool> alive_;
    Array<uint32> users_;
    Array<uint32> rowOf_;
    Array<bool> used_;
    Array<uint32> changed_;
    uint32 liveCount_ = 0;
};

} // namespace rocks::render
