#pragma once

#include "../Private/Timeline/AnimationTimelineItem.h"
#include "../Private/Timeline/AnimationTimelineRowCell.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "../Private/Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEditorTestBench.h"

#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 여러 소스를 잇는 줄과 줄의 이름을 고치는 화면의 장면이다(Docs/Design/AnimationComposition
// 13.16.6절). 소스는 이름 있는 줄마다 시점 항목 하나를 가진 가짜다.
namespace rocks::editor::animation_timeline_rows_test_support {

using namespace animation_composition_editor_test_support;
using Kind = AnimationTimelineItemKind;

struct FakeRow {
    explicit FakeRow(Allocator& allocator) noexcept : name(allocator) {
    }

    uint32 number = 0;
    String name;
    double time = 0.0;
};

class FakeRowSource final : public AnimationTimelineRowSource {
public:
    static constexpr float RowHeight = 20.0f;

    FakeRowSource(Allocator& allocator, Kind item, Kind row) noexcept
        : rows(allocator), filter(allocator), moved(allocator), itemKind(item), rowKind(row) {
    }

    bool Add(uint32 number, StringView name, double time = 0.0) noexcept {
        FakeRow row(rows.GetAllocator());
        row.number = number;
        row.time = time;
        ++revision;
        return row.name.TryAssign(name).IsOk() && rows.TryPushBack(Move(row)).IsOk();
    }

    ui::TrackItemId Item(uint32 number) const noexcept {
        return ToTrackItemId(itemKind, number);
    }

    ui::TrackItemId Row(uint32 number) const noexcept {
        return ToTrackItemId(rowKind, number);
    }

    // 접으면 첫 줄만 보인다.
    AnimationTimelineRow RowAt(usize lane) const noexcept override {
        AnimationTimelineRow row;
        if (lane < LaneCount()) {
            row.id = Row(rows[lane].number);
            row.name = Text::FromValue(rows[lane].name.View());
            row.canRename = canRename;
            row.hasChildren = lane == 0;
            row.isCollapsed = isCollapsed;
        }

        return row;
    }

    void SetCollapsed(usize lane, bool collapsed) noexcept override {
        isCollapsed = lane == 0 ? collapsed : isCollapsed;
        ++revision;
    }

    void ShowAllRows() noexcept override {
        isCollapsed = false;
        ++revision;
    }

    Result<void> SetFilter(StringView text) noexcept override {
        if (failsFilter) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ++revision;
        return filter.TryAssign(text);
    }

    Result<void> FillRowMenu(usize lane, ui::MenuBuilder&) noexcept override {
        menuLane = static_cast<int32>(lane);
        return Result<void>::Success();
    }

    void SetEditing(bool isEditing) noexcept override {
        editing = isEditing;
        ++editingChanges;
    }

    Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept override {
        CHECK(KindOfTrackItem(row) == rowKind);
        return name.IsEmpty() ? Text::FromValue("Empty") : Text();
    }

    void RenameRow(ui::TrackItemId row, StringView name) noexcept override {
        ++renames;
        for (FakeRow& candidate : rows) {
            if (Row(candidate.number) == row) {
                CHECK(candidate.name.TryAssign(name));
                ++revision;
            }
        }
    }

    uint64 Revision() noexcept override {
        return revision;
    }

    usize LaneCount() const noexcept override {
        return isCollapsed && !rows.IsEmpty() ? 1 : rows.Size();
    }

    ui::TrackLane LaneAt(usize) const noexcept override {
        ui::TrackLane lane;
        lane.height = RowHeight;
        return lane;
    }

    Result<void> ReadItems(usize lane, const Interval<double>&,
                           Array<ui::TrackItem>& out) noexcept override {
        return lane < LaneCount() ? out.TryPushBack(ItemOf(lane)) : Result<void>::Success();
    }

    Result<usize> FindItem(ui::TrackItemId id, ui::TrackItem& out) noexcept override {
        for (usize lane = 0; lane < LaneCount(); ++lane) {
            if (Item(rows[lane].number) == id) {
                out = ItemOf(lane);
                return Result<usize>::Success(lane);
            }
        }

        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    Result<void> MoveItems(Span<const ui::TrackItemPlace> places,
                           ui::EditChange) noexcept override {
        moved.Clear();
        return moved.TryAppend(places);
    }

    Result<void> RemoveItems(Span<const ui::TrackItemId>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    bool CanMove(ui::TrackItemId, ui::TrackItemId, ui::TrackItemPart) noexcept override {
        return true;
    }

    bool CanMoveToLane(ui::TrackItemId, usize lane) noexcept override {
        return lane < LaneCount();
    }

    Result<void> ReadSnapTimes(ui::TrackItemId, Array<ui::TrackSnapTime>& out) noexcept override {
        auto done = Result<void>::Success();
        for (const FakeRow& row : rows) {
            done = done ? out.TryPushBack({row.time, Item(row.number)}) : Move(done);
        }

        return done;
    }

    // 첫 항목은 남긴다.
    void KeepRequired(Array<ui::TrackItemId>& items) noexcept override {
        for (usize index = 0; index < items.Size(); ++index) {
            if (items[index] == Item(rows[0].number)) {
                (void)items.TryRemoveAt(index);
                return;
            }
        }
    }

    Array<FakeRow> rows;
    String filter;
    Array<ui::TrackItemPlace> moved;
    Kind itemKind;
    Kind rowKind;
    uint64 revision = 0;
    int32 menuLane = -1;
    int32 editingChanges = 0;
    int32 renames = 0;
    bool isCollapsed = false;
    bool canRename = true;
    bool failsFilter = false;
    bool editing = false;

private:
    ui::TrackItem ItemOf(usize lane) const noexcept {
        ui::TrackItem item;
        item.id = Item(rows[lane].number);
        item.kind = ui::TrackItemKind::Key;
        item.start = rows[lane].time;
        item.end = item.start;
        return item;
    }
};

// 위에 이벤트 줄 둘, 아래에 커브 줄 셋이다.
struct StackBench {
    StackBench() noexcept
        : events(screen.allocator, Kind::Event, Kind::EventTrack),
          curves(screen.allocator, Kind::Segment, Kind::Curve), rows(screen.allocator),
          removed(screen.allocator) {
        ready = events.Add(1, "Steps", 0.25) && events.Add(2, "Combat", 0.5) &&
                curves.Add(1, "Speed", 1.0) && curves.Add(2, "Blend", 1.5) &&
                curves.Add(3, "Lean", 2.0) && Connect();
    }

    bool Connect() noexcept {
        const AnimationTimelineRowStack::Part parts[] = {
            {&events, AnimationTimelineKinds(Kind::Event, Kind::EventTrack)},
            {&curves, AnimationTimelineKinds(Kind::Segment, Kind::Curve)}};
        return rows
            .Initialize(
                {.parts = Span<const AnimationTimelineRowStack::Part>(parts),
                 .beginGroup = Delegate<bool()>::CreateLambda([this]() noexcept {
                     begins += canBegin ? 1 : 0;
                     return canBegin;
                 }),
                 .endGroup = Delegate<void(bool)>::CreateLambda([this](bool) noexcept { ++ends; }),
                 .removeItems = Delegate<Result<void>(Span<const ui::TrackItemId>)>::CreateLambda(
                     [this](Span<const ui::TrackItemId> items) noexcept {
                         ++removals;
                         return removed.TryAppend(items);
                     })})
            .IsOk();
    }

    GridBenchBase screen;
    FakeRowSource events;
    FakeRowSource curves;
    AnimationTimelineRowStack rows;
    Array<ui::TrackItemId> removed;
    int32 begins = 0;
    int32 ends = 0;
    int32 removals = 0;
    bool canBegin = true;
    bool ready = false;
};

// 위의 것을 타임라인 화면에 보인다.
struct RenameBench : StackBench {
    RenameBench() noexcept {
        ready = ready && Make();
    }

    ~RenameBench() noexcept {
        if (view) {
            view->Release();
        }
    }

    bool Make() noexcept {
        auto made = SharedPtr<AnimationTimelineView>::TryMake(screen.allocator, screen.allocator);
        if (!made || !made.Value()->Initialize({.source = &rows,
                                                .listener = &rows,
                                                .shaper = screen.MakeShaper(),
                                                .platform = BlendWindowBench::Clipboard(),
                                                .preferences = &preferences})) {
            return false;
        }

        view = made.Value();
        view->SetTimeline(3.0, {});
        return screen.SetRoot(view) && Refresh();
    }

    // 프레임 하나가 지난 것과 같다.
    bool Refresh() noexcept {
        view->Update();
        return screen.Paint();
    }

    AnimationTimelineRowCell* Cell(usize lane) const noexcept {
        return view->Rows()->FindCell(lane);
    }

    // 줄의 이름 위다.
    Vec2 NameOf(usize lane) const noexcept {
        const ui::Geometry& geometry = Cell(lane)->NameEditor()->GetGeometry();
        return geometry.render.Apply({4.0f, geometry.size.y * 0.5f});
    }

    bool DoubleClick(usize lane) noexcept {
        const Vec2 at = NameOf(lane);
        return screen.Click(at) &&
               screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
               screen.Send(ui::PointerEventType::Up, at, input::MouseButton::Left, 2);
    }

    bool Type(usize lane, StringView text) noexcept {
        return Cell(lane)->IsRenaming() &&
               Cell(lane)->NameEditor()->Box()->Editor().SetText(text).IsOk();
    }

    bool IsShown(usize lane, StringView name) const noexcept {
        return Cell(lane)->NameEditor()->GetText() == name;
    }

    AnimationTimelinePreferences preferences;
    SharedPtr<AnimationTimelineView> view;
};

} // namespace rocks::editor::animation_timeline_rows_test_support
