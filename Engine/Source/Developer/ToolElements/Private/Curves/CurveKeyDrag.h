#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <Core/Optional.h>
#include <ToolElements/Curves/CurveKeyRef.h>
#include <ToolElements/Curves/CurveSnap.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 여러 곡선의 키를 함께 옮기는 동안의 처음 값이다(Docs/Design/UiToolkit 53.12.4절 규칙 1–4 — UE
// FCurveEditorDragOperation_MoveKeys). 되돌리기 묶음은 부르는 쪽이 연다. 움직임마다 처음 값에 전체
// 이동량을 더하므로 오차가 쌓이지 않는다.
//
// 사용 예:
//   (void)drag.AddCurve(id, source, keys);          // 선택한 키만
//   (void)drag.Move(0, dt, dv, snap, EditChange::Interactive);
//   (void)drag.Finish();                            // 또는 drag.Cancel()
//   (void)drag.RemoveOverlapped();
class CurveKeyDrag {
public:
    explicit CurveKeyDrag(Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept;
    usize CurveCount() const noexcept;
    CurveId CurveAt(usize index) const noexcept;

    // 옮긴 키의 시간이 머물 범위다. 비우면 막지 않는다. AddCurve 앞에 부른다. 함께 옮기는 키는
    // 간격을 지킨 채 가장 먼저 닿는 키에서 멈춘다. 처음부터 밖에 있던 키는 더 멀리만 못 간다.
    // 한계에 옮기지 않는 키가 있으면 겹치지 않게 그 바로 안쪽에서 멈춘다. 끝까지 끌 때마다 끝 키를
    // 지우지 않는다.
    void SetTimeLimit(const Optional<Interval<double>>& limit) noexcept;

    // 옮길 키와 지금 값을 기억한다. source는 끝날 때까지 빌린다. keys가 비면 더하지 않는다.
    Result<void> AddCurve(CurveId curve, CurveSource& source,
                          Span<const CurveKeyView> keys) noexcept;
    // 한 곡선의 키를 처음 값에서 time·value만큼 떨어진 자리로 옮긴다. 0이 아닌 축만 snap에 맞추고,
    // 시간은 SetTimeLimit을 따른다.
    // 오류: CurveSource::MoveKeys와 같다(그 곡선은 바뀌지 않는다).
    Result<void> Move(usize index, double time, double value, const CurveSnap& snap,
                      EditChange change) noexcept;
    // 한 곡선의 모든 키를 time·value로 옮긴다(빈 축은 처음 값 그대로). 스냅에 맞추지 않고, 시간은
    // 키마다 SetTimeLimit을 따른다. 오류는 Move와 같다.
    Result<void> MoveTo(usize index, Optional<double> time, Optional<double> value,
                        EditChange change) noexcept;
    // 마지막 자리가 처음과 다른 키가 있는지다.
    bool HasMoved() const noexcept;
    // 마지막 자리를 Final로 쓴다.
    Result<void> Finish() noexcept;
    // 시간이 바뀐 키와 겹친 다른 키를 지운다. 옮긴 키끼리 겹치면 시간 순서로 뒤의 것이 남는다.
    // Finish 뒤에 부른다.
    Result<void> RemoveOverlapped() noexcept;
    // 모든 키를 처음 값으로 돌린다. 한 곡선이 실패해도 나머지는 돌리고 첫 오류를 돌려준다.
    Result<void> Cancel() noexcept;
    void Clear() noexcept;
    // source를 뗀 곡선의 키를 버린다.
    void RemoveCurve(CurveId curve) noexcept;

private:
    struct Group {
        explicit Group(Allocator& allocator) noexcept : start(allocator), last(allocator) {
        }

        CurveId curve = CurveId::None;
        CurveSource* source = nullptr;
        Array<CurveKeyMove> start;
        Array<CurveKeyMove> last;
        // 한계에 있는 옮기지 않는 키를 피한 이 곡선의 한계다.
        Interval<double> limit{0, 0};
    };

    // time 가운데 모든 키가 한계 안에서 함께 갈 수 있는 만큼이다.
    double LimitShift(double time) const noexcept;
    // 처음 시간이 start인 키가 갈 수 있는 자리로 time을 막는다.
    double LimitTime(const Group& group, double start, double time) const noexcept;
    // 한계에 옮기지 않는 키가 있는지 보고 group.limit을 정한다. 오류: 키를 읽지 못함, 할당 실패.
    Result<void> FindLimit(Group& group) const noexcept;
    // 모든 키가 함께 갈 수 있는 만큼을 다시 잰다.
    void MeasureReach() noexcept;
    Result<void> RemoveOverlappedIn(const Group& group) noexcept;
    // 처음 자리나 마지막 자리를 소스에 쓴다. 끄는 동안 밖에서 지운 키는 빼고 다시 쓴다(소스는
    // 하나라도 없으면 모두 거절한다).
    Result<void> Write(Group& group, bool restore, EditChange change) noexcept;

    Allocator& allocator_;
    Array<Group> groups_;
    Optional<Interval<double>> limit_;
    // 모든 키가 함께 갈 수 있는 시간이다. 0을 품는다.
    Interval<double> reach_{0, 0};
};

} // namespace rocks::ui
