#pragma once

#include "AnimationTimelineItem.h"
#include "AnimationTimelineRowSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditListener.h>

namespace rocks::editor {

// 여러 소스의 줄을 위에서 아래로 이어 타임라인 화면에 소스 하나로 보인다(Docs/Design/
// AnimationComposition 13.16.6절). 줄의 자리를 소스마다의 것으로 바꾸고, 항목을 가진 소스에 일을
// 넘긴다. 화면의 listener도 이것이다. 편집 묶음은 이것만 열고 닫는다.
//
// 한 번에 옮기는 것은 한 소스의 항목이다. 여러 소스의 항목을 골라 키보드로 옮기면 Unsupported다.
// 지우기는 함께 한다.
//
// 사용 예:
//   AnimationTimelineRowStack rows(allocator);
//   (void)rows.Initialize({
//       .parts = {{&tracks, AnimationTimelineKinds(Kind::Section, Kind::Segment, Kind::Track)},
//                 {&events, AnimationTimelineKinds(Kind::Event, Kind::EventTrack)}},
//       .beginGroup = ..., .endGroup = ..., .removeItems = ...});
//   (void)view->Initialize({.source = &rows, .listener = &rows, ...});
//
// 소스와 처리기가 가리키는 것이 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationTimelineRowStack final : public AnimationTimelineRowSource, public ui::EditListener {
public:
    struct Part {
        AnimationTimelineRowSource* source = nullptr;
        // 이 소스가 가진 항목과 줄의 종류들이다(AnimationTimelineKinds).
        uint32 kinds = 0;
    };

    struct Args {
        // 위에서부터의 차례다. 종류는 겹치지 않는다.
        Span<const Part> parts{};
        // 편집 묶음을 연다. 다른 화면이 이미 열었으면 거짓이고, 그동안의 쓰기를 모두 거절한다.
        Delegate<bool()> beginGroup{};
        Delegate<void(bool applied)> endGroup{};
        // 고른 것을 한꺼번에 지운다. 열린 묶음 안에서 부른다. 소스마다 지우면 뒤의 것이 앞의 것을
        // 덮는다.
        Delegate<Result<void>(Span<const ui::TrackItemId>)> removeItems{};
    };

    explicit AnimationTimelineRowStack(Allocator& allocator) noexcept;
    ~AnimationTimelineRowStack() noexcept override;

    AnimationTimelineRowStack(const AnimationTimelineRowStack&) = delete;
    AnimationTimelineRowStack& operator=(const AnimationTimelineRowStack&) = delete;

    // 한 번만 부른다(AlreadyExists). 오류: 소스나 처리기가 없거나 종류가 겹침 InvalidArgument, 할당
    // 실패.
    Result<void> Initialize(Args&& args) noexcept;

    // ---- AnimationTimelineRowSource ----

    AnimationTimelineRow RowAt(usize lane) const noexcept override;
    void SetCollapsed(usize lane, bool collapsed) noexcept override;
    void ShowAllRows() noexcept override;
    Result<void> SetFilter(StringView text) noexcept override;
    Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept override;
    Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept override;
    void RenameRow(ui::TrackItemId row, StringView name) noexcept override;
    // 부르지 않는다. 묶음은 BeginEdit이 연다.
    void SetEditing(bool isEditing) noexcept override;

    // ---- ui::TrackLaneSource ----

    uint64 Revision() noexcept override;
    usize LaneCount() const noexcept override;
    ui::TrackLane LaneAt(usize lane) const noexcept override;
    Text LaneCaption(usize lane) const noexcept override;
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
    void KeepRequired(Array<ui::TrackItemId>& items) noexcept override;
    Result<void> PaintLane(usize lane, ui::PaintList& list, const ui::Geometry& area,
                           const Interval<double>& time, int32 layer) noexcept override;

    // ---- ui::EditListener ----

    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

private:
    // 줄 하나가 있는 소스와 그 안의 자리다.
    struct Place {
        // 없는 줄이면 null이다.
        AnimationTimelineRowSource* source = nullptr;
        usize lane = 0;
    };

    Place PlaceOf(usize lane) const noexcept;
    // id의 종류를 가진 소스와 그 첫 줄의 자리다.
    Place SourceOf(ui::TrackItemId id) const noexcept;

    Allocator& allocator_;
    Array<Part> parts_;
    Delegate<bool()> beginGroup_{};
    Delegate<void(bool)> endGroup_{};
    Delegate<Result<void>(Span<const ui::TrackItemId>)> removeItems_{};
    // 소스마다 준 글이다. 하나라도 실패하면 이것으로 되돌린다.
    String filter_;
    bool isOpen_ = false;
};

} // namespace rocks::editor
