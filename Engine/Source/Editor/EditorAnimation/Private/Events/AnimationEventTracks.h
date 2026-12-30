#pragma once

#include "../Timeline/AnimationTimelineNumberedName.h"
#include "../Timeline/AnimationTimelineRowGroup.h"
#include "../Timeline/AnimationTimelineRowSource.h"

#include <AnimationTools/AnimationEventMove.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <ToolElements/Time/TimeDisplay.h>

namespace rocks::editor {

class AnimationEventEditing;

// 줄의 메뉴를 채운다. track은 트랙의 번호(AnimationEventEditing::TrackNumber)이고, 머리 줄이면 비어
// 있다. 메뉴를 연 뒤 트랙이 없어질 수 있으므로 명령을 할 때 다시 찾는다.
using AnimationEventRowMenu =
    Delegate<Result<void>(const Optional<uint32>& track, ui::MenuBuilder& menu)>;

// 이벤트 트랙의 줄과 이벤트를 타임라인 화면에 주고, 끌기를 초안의 편집으로
// 바꾼다(Docs/Design/AnimationComposition 13.16.7절). 맨 위에 Events 머리 줄이 있고 그 아래가
// 트랙이다. 시점 이벤트는 키, 구간은 막대다. 없는 트랙의 이벤트는 마지막 줄에 보이고, 옮기면 그
// 트랙의 것이 된다.
//
// 화면에는 AnimationTimelineRowStack으로 이어 준다. 묶음과 지우기는 그것이 한다. 여기의
// RemoveItems는 Unsupported다. editing이 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationEventTracks final : public AnimationTimelineRowSource {
public:
    explicit AnimationEventTracks(AnimationEventEditing& editing) noexcept;
    ~AnimationEventTracks() noexcept override;

    AnimationEventTracks(const AnimationEventTracks&) = delete;
    AnimationEventTracks& operator=(const AnimationEventTracks&) = delete;

    // 끄는 것이 이벤트의 시작과 구간의 끝에 붙을지다. 다음 끌기부터 쓴다.
    void SetSnapsToEvents(bool snaps) noexcept {
        snaps_ = snaps;
    }

    // 툴팁의 시간을 보이는 방식이다.
    void SetTimeDisplay(ui::TimeDisplay display) noexcept;
    // 주면 이벤트의 이름 앞에 타이밍 번호를 붙인다. 비우면 붙이지 않는다.
    void SetTimingNumbers(AnimationTimelineTimingNumber&& numbers) noexcept;
    // 주지 않으면 줄에 메뉴가 없다.
    void SetRowMenu(AnimationEventRowMenu&& menu) noexcept;

    // lane의 트랙(Draft의 자리)이다. 머리 줄이거나 없는 줄이면 비어 있다.
    Optional<uint32> TrackAt(usize lane) const noexcept;
    // 접히거나 걸러져 보이지 않으면 비어 있다.
    Optional<usize> LaneOfTrack(uint32 track) const noexcept;

    // ---- AnimationTimelineRowSource ----

    AnimationTimelineRow RowAt(usize lane) const noexcept override;
    void SetCollapsed(usize lane, bool collapsed) noexcept override;
    void ShowAllRows() noexcept override;
    Result<void> SetFilter(StringView text) noexcept override;
    Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept override;
    void SetEditing(bool isEditing) noexcept override;
    Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept override;
    void RenameRow(ui::TrackItemId row, StringView name) noexcept override;

    // ---- ui::TrackLaneSource ----

    uint64 Revision() noexcept override;
    usize LaneCount() const noexcept override;
    ui::TrackLane LaneAt(usize lane) const noexcept override;
    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<ui::TrackItem>& out) noexcept override;
    Result<usize> FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept override;
    Result<void> MoveItems(Span<const ui::TrackItemPlace> places,
                           ui::EditChange change) noexcept override;
    Result<void> RemoveItems(Span<const ui::TrackItemId> items) noexcept override;
    bool CanMove(ui::TrackItemId pressed, ui::TrackItemId item,
                 ui::TrackItemPart part) noexcept override;
    bool CanMoveToLane(ui::TrackItemId item, usize lane) noexcept override;
    Result<void> ReadSnapTimes(ui::TrackItemId pressed,
                               Array<ui::TrackSnapTime>& out) noexcept override;

private:
    Text HeaderName() const noexcept;
    ui::TrackItem EventItem(uint32 event) const noexcept;
    Text EventToolTip(uint32 event, const Text& name) const noexcept;
    Text TimeText(double seconds) const noexcept;

    Result<void> MoveEvents(Span<const AnimationEventMove> moves, double offset) noexcept;
    // startOffset과 endOffset 가운데 하나만 0이 아니다.
    Result<void> TrimEvent(uint32 event, double startOffset, double endOffset) noexcept;

    AnimationEventEditing& editing_;
    AnimationEventRowMenu rowMenu_{};
    bool snaps_ = false;
    ui::TimeDisplay timeDisplay_ = ui::TimeDisplay::Frames;
    AnimationTimelineTimingNumber timingNumbers_{};

    AnimationTimelineRowGroup group_;
    uint64 revision_ = 0;
    uint64 editingRevision_ = 0;
    bool canEdit_ = false;

    // ---- 열린 묶음 ----

    bool isOpen_ = false;
    // 끌기를 시작한 이벤트다. 키보드로 옮기면 None이다.
    ui::TrackItemId pressed_ = ui::TrackItemId::None;
};

} // namespace rocks::editor
