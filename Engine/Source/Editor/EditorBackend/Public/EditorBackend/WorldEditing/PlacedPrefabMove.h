#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

namespace detail {

class PlacedPrefabMoveRecord;

} // namespace detail

// 레벨에 놓은 prefab 인스턴스들을 끌어 옮기는 동안의 상태다. 끄는 동안은 자리만 바꾸고 기록은
// Commit에서 하나만 남는다. 한 번에 옮기려면 MovePlacedPrefabsRecorded를 쓴다.
//
// 부르는 쪽이 Begin부터 Commit이나 Cancel까지 Transaction을 열어 둔다. 그동안 undo와 redo는
// Busy다. 같은 Transaction에 보통 Actor의 편집을 함께 기록해도 된다. 게임 스레드 전용이고,
// history와 world보다 먼저 부순다. 끄는 중에 부수면 처음 자리로 되돌린다.
//
// 사용 예(gizmo로 끌기):
//   PlacedPrefabMove move;
//   if (auto begun = move.Begin(history, world, keys); !begun) { return begun; }
//   ... 마우스가 움직일 때마다: (void)move.Update(transforms);
//   return released ? move.Commit() : move.Cancel();
class ROCKS_EDITORBACKEND_API PlacedPrefabMove {
public:
    PlacedPrefabMove() noexcept;
    ~PlacedPrefabMove();
    PlacedPrefabMove(const PlacedPrefabMove&) = delete;
    PlacedPrefabMove& operator=(const PlacedPrefabMove&) = delete;

    // 지금 자리를 처음 자리로 삼아 끌기를 시작한다. 오류: 이미 끄는 중이거나 Tick이나 hook 안, 다른
    // 편집 진행 중 Busy, 열린 Transaction이 없음 NotFound, 빈 목록·빈 열쇠·겹친 열쇠
    // InvalidArgument, 없는 열쇠 NotFound, 서비스가 없음·읽기 전용 레벨 Unsupported, 할당 실패.
    Result<void> Begin(TransactionHistory& history, World& world, Span<const Guid> keys) noexcept;

    // 인스턴스들을 옮긴다. transforms는 Begin의 keys와 순서와 수가 같고 World 좌표(cm)다. 하나라도
    // 실패하면 앞의 자리에 둔다. 오류: 끄는 중이 아님 NotReady, 수가 다름·무효 Transform
    // InvalidArgument, 끄는 동안 사라진 인스턴스 NotFound, SetPrefabInstanceTransform의 오류.
    Result<void> Update(Span<const Transform> transforms) noexcept;

    // 열린 Transaction에 기록 하나를 남기고 끝낸다. 처음과 끝이 같은 인스턴스는 빼고, 남은 것이
    // 없으면 기록하지 않는다. 기록하지 못하면 처음 자리로 되돌린다. 오류: 끄는 중이 아님 NotReady,
    // 기록의 오류.
    Result<void> Commit() noexcept;

    // 처음 자리로 되돌리고 끝낸다. 끄는 중이 아니면 아무것도 하지 않는다. 오류:
    // SetPrefabInstanceTransform의 오류.
    Result<void> Cancel() noexcept;

    bool IsActive() const noexcept;

private:
    TransactionHistory* history_ = nullptr;
    UniquePtr<detail::PlacedPrefabMoveRecord> record_;
};

} // namespace rocks::editor
