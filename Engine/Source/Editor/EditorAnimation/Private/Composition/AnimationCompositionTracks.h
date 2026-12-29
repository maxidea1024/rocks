#pragma once

#include "../Timeline/AnimationTimelineRowSource.h"
#include "AnimationCompositionItem.h"

#include <AnimationTools/AnimationCompositionSegmentIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Time/TimeDisplay.h>

namespace rocks::editor {

class AnimationCompositionEdits;

// 끄는 것이 어디에 붙을지다. 프레임에 맞추는 것은 화면(TimeScale)이 한다.
struct AnimationCompositionSnapping {
    // 섹션의 시작이다.
    bool sections = true;
    // 모든 줄의 세그먼트의 시작과 끝이다.
    bool segments = true;
};

// 슬롯 줄의 메뉴를 채운다. track은 줄의 번호(AnimationCompositionEdits::TrackNumber)다. 메뉴를 연
// 뒤 줄이 없어질 수 있으므로 명령을 할 때 FindTrack으로 다시 찾는다.
using AnimationCompositionRowMenu = Delegate<Result<void>(uint32 track, ui::MenuBuilder& menu)>;

// 컴포지션의 줄과 항목을 타임라인 화면에 주고, 끌기와 지우기를 초안의 편집으로
// 바꾼다(Docs/Design/AnimationComposition 13.14.4절). 맨 위의 머리 줄에 섹션이 표시(marker)로 있고,
// 그 아래에 슬롯마다 한 줄이 있다.
//
// 화면의 listener로도 준다. 끄는 묶음이 AnimationCompositionEdits의 묶음이 된다. 에셋에는
// EndEdit(true)에서 한 번 쓴다.
//
// 사용 예:
//   AnimationCompositionTracks tracks(edits);
//   auto view = ui::TrackLaneView... ({.scale = scale, .source = &tracks, .listener = &tracks,
//   ...});
//
// edits가 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationCompositionTracks final : public AnimationTimelineRowSource,
                                         public ui::EditListener {
public:
    explicit AnimationCompositionTracks(AnimationCompositionEdits& edits) noexcept;
    ~AnimationCompositionTracks() noexcept override;

    AnimationCompositionTracks(const AnimationCompositionTracks&) = delete;
    AnimationCompositionTracks& operator=(const AnimationCompositionTracks&) = delete;

    // 다음 끌기부터 쓴다.
    void SetSnapping(const AnimationCompositionSnapping& snapping) noexcept {
        snapping_ = snapping;
    }

    // 툴팁의 시간을 보이는 방식이다.
    void SetTimeDisplay(ui::TimeDisplay display) noexcept;
    // 주지 않으면 슬롯 줄에 메뉴가 없다.
    void SetRowMenu(AnimationCompositionRowMenu&& menu) noexcept;

    // lane의 슬롯 줄(Draft의 자리)이다. 머리 줄이거나 없는 줄이면 비어 있다.
    Optional<uint32> TrackAt(usize lane) const noexcept;
    // 접히거나 걸러져 보이지 않으면 비어 있다.
    Optional<usize> LaneOfTrack(uint32 track) const noexcept;
    // 거르기를 풀고 접은 줄을 펼친다. 다음 Revision부터 보인다.
    void ShowAllRows() noexcept;
    // 섹션이 있는 머리 줄이다. 걸러져 보이지 않으면 비어 있다.
    Optional<usize> HeaderLane() const noexcept;

    // ---- AnimationTimelineRowSource ----

    AnimationTimelineRow RowAt(usize lane) const noexcept override;
    void SetCollapsed(usize lane, bool collapsed) noexcept override;
    Result<void> SetFilter(StringView text) noexcept override;
    Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept override;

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
    Result<void> ReadSnapTimes(ui::TrackItemId pressed,
                               Array<ui::TrackSnapTime>& out) noexcept override;
    void KeepRequired(Array<ui::TrackItemId>& items) noexcept override;

    // ---- ui::EditListener ----

    // label은 쓰지 않는다. 되돌리기의 이름은 옮긴 것의 종류와 수로 정한다.
    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

private:
    // 끄는 동안 막대를 초안의 자리가 아닌 곳에 보이는 방법이다.
    enum class Follow : uint8 {
        // 모두 초안의 자리다.
        None,
        // 옮기는 막대가 포인터를 따라온다.
        Move,
        // 자르는 막대의 뒤 끝과 나머지 항목이 처음 자리에 있다.
        TrimStart,
    };

    struct Place {
        double start = 0.0;
        double end = 0.0;
    };

    // 항목을 처음 자리(Stored)의 번호로 나눈 것이다.
    struct Picked {
        explicit Picked(Allocator& allocator) noexcept : sections(allocator), segments(allocator) {
        }

        Array<uint32> sections;
        Array<AnimationCompositionSegmentIndex> segments;
    };

    Allocator& GetAllocator() const noexcept;
    Result<void> BuildRows() noexcept;
    // 줄의 이름에 거르는 글이 있는지다.
    bool PassesFilter(uint32 track) const noexcept;
    bool HeaderPassesFilter() const noexcept;
    Text GroupName() const noexcept;

    Place SegmentPlace(uint32 track, uint32 segment) const noexcept;
    double SectionTime(uint32 section) const noexcept;
    ui::TrackItem SegmentItem(uint32 track, uint32 segment) const noexcept;
    ui::TrackItem SectionItem(uint32 section) const noexcept;
    Text SegmentToolTip(uint32 track, uint32 segment, const Text& name,
                        const Text& note) const noexcept;
    Text TimeText(double seconds) const noexcept;

    // 묶음이 열려 있고 고칠 수 있는지다.
    Result<void> CheckGroup() const noexcept;
    Result<void> Pick(ui::TrackItemId id, Picked& out) const noexcept;
    Result<void> MoveSections(const Picked& picked, double offset) noexcept;
    Result<void> MoveSegments(const Picked& picked, double offset, ui::EditChange change) noexcept;
    Result<void> TrimSegment(AnimationCompositionSegmentIndex segment, double startOffset,
                             double endOffset, ui::EditChange change) noexcept;

    AnimationCompositionEdits& edits_;
    AnimationCompositionRowMenu rowMenu_{};
    AnimationCompositionSnapping snapping_{};
    ui::TimeDisplay timeDisplay_ = ui::TimeDisplay::Frames;

    // ---- 줄 ----

    // 보이는 줄마다 슬롯 줄의 자리나 HeaderRow다.
    Array<uint32> rows_;
    String filter_;
    bool isCollapsed_ = false;
    bool needsRows_ = true;
    uint64 revision_ = 0;
    uint64 editsRevision_ = 0;
    bool canEdit_ = false;

    // ---- 열린 묶음 ----

    bool isOpen_ = false;
    StringView title_{};
    // 끌기를 시작한 항목이다. 키보드로 옮기면 None이다.
    ui::TrackItemId pressed_ = ui::TrackItemId::None;
    Follow follow_ = Follow::None;
    double followOffset_ = 0.0;
    // 끄는 항목이다.
    Array<ui::TrackItemId> moving_;
};

} // namespace rocks::editor
