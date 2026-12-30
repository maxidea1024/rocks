#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackItem.h>
#include <ToolElements/Time/TrackSnapTime.h>

namespace rocks::ui {

class PaintList;
struct Geometry;

// 트랙 화면이 읽고 고치는 자료다(Docs/Design/UiToolkit 53.12.8절). 시퀀스나 애니메이션 컴포지션을
// 가진 쪽이 구현한다. 행은 화면에 보이는 순서이고, 접힌 행은 넣지 않는다.
//
// - 쓰기 함수는 전부 되거나 하나도 되지 않는다. 읽기 전용이면 Unsupported다.
// - 되돌리기 기록은 화면의 EditListener가 묶는다. 소스는 값만 바꾼다.
// - 묶음이 열려 있는 동안 줄의 순서와 수를 바꾸지 않는다. 화면이 처음 줄의 번호로 되돌린다.
// - 아래의 규칙 함수들은 기본 구현이 있다. 필요한 것만 재정의한다.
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
    // 줄의 왼쪽 끝에 적는 글이다. 옆으로 넘겨도 그 자리에 있다. 항목 대신 줄의 뜻을 적을 때 쓰며,
    // 항목과 겹치면 항목의 아래에 그린다. 비어 있으면 없다.
    virtual Text LaneCaption(usize lane) const noexcept {
        (void)lane;
        return {};
    }

    // time과 겹치는 항목을 out 끝에 더한다. 뒤의 것이 위에 그려진다. 오류: 할당 실패.
    virtual Result<void> ReadItems(usize lane, const Interval<double>& time,
                                   Array<TrackItem>& out) noexcept = 0;
    // 항목 하나를 out에 쓰고 그 행을 돌려준다. 오류: 없거나 접힌 행의 항목이면 NotFound.
    virtual Result<usize> FindItem(TrackItemId id, TrackItem& out) noexcept = 0;

    // 항목을 새 자리로 옮긴다. 같은 자리의 다른 항목을 지우지 않는다. 받을 수 없는 시간은 갈 수
    // 있는 데까지 잘라도 된다(화면이 FindItem으로 다시 읽는다). 오류: 비유한·거꾸로 된 값이나 없는
    // 줄 InvalidArgument, NotFound, Unsupported, 할당 실패.
    virtual Result<void> MoveItems(Span<const TrackItemPlace> places,
                                   EditChange change) noexcept = 0;
    // 오류: NotFound, Unsupported, 할당 실패.
    virtual Result<void> RemoveItems(Span<const TrackItemId> items) noexcept = 0;

    // pressed의 part를 끌 때 고른 항목 item도 함께 옮길지다. 끌기를 시작할 때 고른 것마다 한 번
    // 묻고, pressed 자신도 묻는다. 자신이 거짓이면 끌 수 없는 항목이다. 포인터가 막대의 끝에 있을
    // 때도 그 막대를 묻는다(거짓이면 손잡이가 없다). 자주 부르므로 값만 보고 답한다. 키보드로 옮길
    // 때는 pressed가 None이다. 읽기 전용은 묻지 않는다.
    //
    // 예(같은 종류만 함께 옮긴다):
    //   return pressed == TrackItemId::None || KindOf(pressed) == KindOf(item);
    virtual bool CanMove(TrackItemId pressed, TrackItemId item, TrackItemPart part) noexcept {
        (void)pressed;
        (void)item;
        (void)part;
        return true;
    }

    // item을 lane으로 끌어 옮길 수 있는지다. 있는 줄이고 읽기 전용이 아니며 끌기를 시작한 줄이 아닐
    // 때만 묻는다. 끄는 동안 여러 번 묻고, 그때 항목은 이미 lane에 있을 수 있다. item과 lane의
    // 종류만 보고 답한다.
    virtual bool CanMoveToLane(TrackItemId item, usize lane) noexcept {
        (void)item;
        (void)lane;
        return false;
    }

    // pressed를 끌 때 붙을 시간들을 out 끝에 더한다. 끌기를 시작할 때 BeginEdit보다 먼저 한 번
    // 부른다. 옮기는 항목의 것은 화면이 뺀다. 오류: 할당 실패.
    virtual Result<void> ReadSnapTimes(TrackItemId pressed, Array<TrackSnapTime>& out) noexcept {
        (void)pressed;
        (void)out;
        return Result<void>::Success();
    }

    // 함께 지우려는 항목들에서 남겨야 할 것을 뺀다. RemoveItems 앞에 부른다. 하나는 남아야 하는
    // 항목처럼 목록 전체를 보아야 정해지는 규칙에 쓴다.
    virtual void KeepRequired(Array<TrackItemId>& items) noexcept {
        (void)items;
    }

    // TrackLane::sourcePainted인 줄을 그린다. area는 줄의 상자이고 밖은 잘린다. time은 area의 왼쪽
    // 끝과 오른쪽 끝의 시간이다. 바뀌면 Revision이 커져야 다시 그린다. 오류는 그리기를 멈춘다.
    virtual Result<void> PaintLane(usize lane, PaintList& list, const Geometry& area,
                                   const Interval<double>& time, int32 layer) noexcept {
        (void)lane;
        (void)list;
        (void)area;
        (void)time;
        (void)layer;
        return Result<void>::Success();
    }
};

} // namespace rocks::ui
