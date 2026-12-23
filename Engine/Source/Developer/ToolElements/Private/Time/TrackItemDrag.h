#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackLaneSource.h>

namespace rocks::ui {

class TimeScale;

// 고른 트랙 항목을 함께 옮기거나 자르는 동안의 처음 자리다(Docs/Design/UiToolkit 53.12.4절 규칙
// 1–4). 되돌리기 묶음은 부르는 쪽이 연다. 움직임마다 처음 자리에 전체 이동량을 더한다.
//
// 사용 예:
//   (void)drag.Begin(source, selection, TrackItemPart::Body);
//   (void)drag.Move(scale, seconds, EditChange::Interactive);
//   (void)drag.Finish();                 // 또는 drag.Cancel()
//   (void)drag.RemoveOverlapped();
class TrackItemDrag {
public:
    explicit TrackItemDrag(Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept;
    // 고칠 수 있는 항목의 지금 자리를 기억한다. part가 Body가 아니면 막대만이다. source는 끝날
    // 때까지 빌린다. 사라진 항목은 건너뛴다. 오류: 할당 실패(아무것도 기억하지 않는다).
    Result<void> Begin(TrackLaneSource& source, const HashSet<TrackItemId>& selection,
                       TrackItemPart part) noexcept;
    // 처음 자리에서 seconds만큼 옮기거나 자른다. 결과는 scale의 프레임에 맞춘다. 오류:
    // TrackLaneSource::MoveItems와 같다.
    Result<void> Move(const TimeScale& scale, double seconds, EditChange change) noexcept;
    // 마지막 자리가 처음과 다른 항목이 있는지다.
    bool HasMoved() const noexcept;
    // 마지막 자리를 Final로 쓴다.
    Result<void> Finish() noexcept;
    // 시간이 바뀐 키와 겹친 같은 행의 다른 키를 지운다. Finish 뒤에 부른다.
    Result<void> RemoveOverlapped() noexcept;
    Result<void> Cancel() noexcept;
    void Clear() noexcept;

private:
    struct Origin {
        usize lane = 0;
        TrackItemKind kind = TrackItemKind::Key;
    };

    Result<void> RemoveOverlappedIn(usize lane) noexcept;
    // 처음 자리나 마지막 자리를 소스에 쓴다. 끄는 동안 밖에서 지운 항목은 빼고 다시 쓴다(소스는
    // 하나라도 없으면 모두 거절한다).
    Result<void> Write(bool restore, EditChange change) noexcept;

    Allocator& allocator_;
    TrackLaneSource* source_ = nullptr;
    TrackItemPart part_ = TrackItemPart::Body;
    Array<Origin> origins_;
    Array<TrackItemPlace> start_;
    Array<TrackItemPlace> last_;
};

} // namespace rocks::ui
