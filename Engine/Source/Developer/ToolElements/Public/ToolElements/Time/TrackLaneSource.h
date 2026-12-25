#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Time/TrackItem.h>

namespace rocks::ui {

// 트랙 화면이 읽고 고치는 자료다(Docs/Design/UiToolkit 53.12.8절). 시퀀스나 애니메이션 컴포지션을
// 가진 쪽이 구현한다. 행은 화면에 보이는 순서이고, 접힌 행은 넣지 않는다.
//
// - 쓰기 함수는 전부 되거나 하나도 되지 않는다. 읽기 전용이면 Unsupported다.
// - 되돌리기 기록은 화면의 EditListener가 묶는다. 소스는 값만 바꾼다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예(행 하나에 키만 있는 소스):
//   Result<void> ReadItems(usize, const Interval<double>& time,
//                          Array<TrackItem>& out) noexcept override {
//       for (const MyKey& key : keys_) {
//           if (time.Contains(key.time)) { ... out.TryPushBack(...) ... }
//       }
//   }
class TrackLaneSource {
public:
    virtual ~TrackLaneSource() = default;

    // 행이나 항목이 바뀔 때마다 커진다. 이 interface 밖에서 바뀐 것도 알아채야 한다. 화면이
    // 프레임마다 부른다.
    virtual uint64 Revision() noexcept = 0;
    virtual usize LaneCount() const noexcept = 0;
    virtual TrackLane LaneAt(usize lane) const noexcept = 0;
    // time과 겹치는 항목을 out 끝에 더한다. 뒤의 것이 위에 그려진다. 오류: 할당 실패.
    virtual Result<void> ReadItems(usize lane, const Interval<double>& time,
                                   Array<TrackItem>& out) noexcept = 0;
    // 항목 하나를 out에 쓰고 그 행을 돌려준다. 오류: 없거나 접힌 행의 항목이면 NotFound.
    virtual Result<usize> FindItem(TrackItemId id, TrackItem& out) noexcept = 0;

    // 항목을 새 자리로 옮긴다. 같은 자리의 다른 항목을 지우지 않는다. 오류: 비유한·거꾸로 된 값
    // InvalidArgument, NotFound, Unsupported, 할당 실패.
    virtual Result<void> MoveItems(Span<const TrackItemPlace> places,
                                   EditChange change) noexcept = 0;
    // 오류: NotFound, Unsupported, 할당 실패.
    virtual Result<void> RemoveItems(Span<const TrackItemId> items) noexcept = 0;
};

} // namespace rocks::ui
