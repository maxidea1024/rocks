#pragma once

#include "TrackSnap.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Optional.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackLaneSource.h>

namespace rocks::ui {

class TimeScale;

// 처음 자리에서 얼마나 옮길지다.
struct TrackDragStep {
    double seconds = 0;
    // 줄의 수다(아래가 양수). 막대를 자를 때는 쓰지 않는다. 항목이 갈 수 있는 만큼으로 줄인다.
    int64 lanes = 0;
    // 붙은 자리다. 있으면 seconds 대신 쓰고 프레임에 다시 맞추지 않는다.
    Optional<TrackSnap> snap{};
    // 붙은 항목이다. 붙은 끝을 snap의 시간과 똑같이 둔다(빼고 더하는 셈의 오차가 남지 않는다).
    TrackItemId snapped = TrackItemId::None;
};

// 고른 트랙 항목을 함께 옮기거나 자르는 동안의 처음 자리다(Docs/Design/UiToolkit 53.12.4절 규칙
// 1–4). 되돌리기 묶음은 부르는 쪽이 연다. 움직임마다 처음 자리에 전체 이동량을 더한다.
//
// 사용 예:
//   (void)drag.Begin(source, selection, pressed, TrackItemPart::Body);
//   (void)drag.Move(scale, {.seconds = seconds}, EditChange::Interactive);
//   (void)drag.Finish();                 // 또는 drag.Cancel()
//   (void)drag.RemoveOverlapped();
class TrackItemDrag {
public:
    explicit TrackItemDrag(Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept;
    // 고칠 수 있고 소스가 허락하는(TrackLaneSource::CanMove) 항목의 지금 자리를 기억한다. pressed가
    // 그런 항목이 아니면 하나도 기억하지 않는다. 키보드로 옮길 때는 pressed가 None이다. part가
    // 끝이면 막대만이다. source는 끝날 때까지 빌린다. 사라진 항목은 건너뛴다. 오류: 할당
    // 실패(아무것도 기억하지 않는다).
    Result<void> Begin(TrackLaneSource& source, const HashSet<TrackItemId>& selection,
                       TrackItemId pressed, TrackItemPart part) noexcept;
    // 처음 자리에서 옮기거나 자른다. 결과는 scale의 프레임에 맞춘다. 오류:
    // TrackLaneSource::MoveItems와 같다.
    Result<void> Move(const TimeScale& scale, const TrackDragStep& step,
                      EditChange change) noexcept;
    // 옮기는 항목인지다.
    bool Contains(TrackItemId id) const noexcept;
    // 옮기는 항목의 처음 자리다. 없으면 null이다.
    const TrackItemPlace* StartOf(TrackItemId id) const noexcept;
    // 소스에 있는 지금 자리를 다시 읽어 처음과 다른 항목이 있는지 본다. 소스는 준 시간을 자를 수
    // 있다.
    bool HasMoved() noexcept;
    // 마지막 자리를 Final로 쓰고, 소스가 자른 자리를 다시 읽는다.
    Result<void> Finish() noexcept;
    // 자리가 바뀐 키와 겹친 같은 행의 다른 키를 지운다. TrackLane::keepOverlappedKeys인 행은 그대로
    // 둔다. Finish 뒤에 부른다.
    Result<void> RemoveOverlapped() noexcept;
    Result<void> Cancel() noexcept;
    void Clear() noexcept;

private:
    // 모든 항목이 갈 수 있는 줄 수다. lanes에서 0쪽으로 줄인다. 같은 lanes면 다시 묻지 않는다.
    int64 FitLanes(int64 lanes) noexcept;
    // last_를 처음 자리에서 step만큼 옮긴 자리로 채운다.
    void Place(const TimeScale& scale, const TrackDragStep& step) noexcept;
    // 소스에 없는 항목을 뺀다. 뺀 것이 있는지를 돌려준다.
    bool DropMissing() noexcept;
    // last_를 소스에 있는 자리로 바꾼다.
    void ReadBack() noexcept;
    Result<void> RemoveOverlappedIn(usize lane) noexcept;
    // 처음 자리나 마지막 자리를 소스에 쓴다. 끄는 동안 밖에서 지운 항목은 빼고 다시 쓴다(소스는
    // 하나라도 없으면 모두 거절한다).
    Result<void> Write(bool restore, EditChange change) noexcept;

    Allocator& allocator_;
    TrackLaneSource* source_ = nullptr;
    TrackItemPart part_ = TrackItemPart::Body;
    // start_·last_와 같은 차례다.
    Array<TrackItemKind> kinds_;
    Array<TrackItemPlace> start_;
    Array<TrackItemPlace> last_;
    HashSet<TrackItemId> moving_;
    // 마지막으로 물은 줄 수와 그 답이다.
    Optional<int64> askedLanes_;
    int64 fittedLanes_ = 0;
};

} // namespace rocks::ui
