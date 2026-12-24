#include "CurveViewTestBench.h"

#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneSource.h>
#include <ToolElements/Time/TrackLaneView.h>

// 구간과 키를 고치는 트랙 화면이다(Docs/Design/UiToolkit 53.12.8절).

namespace rocks::ui {

namespace track_lane_view_tests {

using curve_test_support::EditLog;
using curve_test_support::Near;

struct FakeItem {
    TrackItemId id;
    usize lane;
    TrackItemKind kind;
    double start;
    double end;
    bool readOnly = false;
};

class FakeTracks final : public TrackLaneSource {
public:
    explicit FakeTracks(Allocator& allocator) noexcept : items(allocator) {
    }

    bool Key(uint64 id, usize lane, double time) noexcept {
        return Add({TrackItemId{id}, lane, TrackItemKind::Key, time, time});
    }

    bool Bar(uint64 id, usize lane, double start, double end, bool readOnly = false) noexcept {
        return Add({TrackItemId{id}, lane, TrackItemKind::Bar, start, end, readOnly});
    }

    bool Add(const FakeItem& item) noexcept {
        ++revision;
        return static_cast<bool>(items.TryPushBack(item));
    }

    const FakeItem* Find(uint64 id) const noexcept {
        for (const FakeItem& item : items) {
            if (item.id == TrackItemId{id}) {
                return &item;
            }
        }

        return nullptr;
    }

    uint64 Revision() noexcept override {
        return revision;
    }

    usize LaneCount() const noexcept override {
        return laneCount;
    }

    TrackLane LaneAt(usize lane) const noexcept override {
        return {.height = 20, .readOnly = lane == readOnlyLane};
    }

    Result<void> ReadItems(usize lane, const Interval<double>& time,
                           Array<TrackItem>& out) noexcept override {
        ++reads;
        for (const FakeItem& item : items) {
            if (item.lane == lane && item.end >= time.min && item.start <= time.max) {
                if (auto added = out.TryPushBack(Read(item)); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<usize> FindItem(TrackItemId id, TrackItem& out) noexcept override {
        const FakeItem* item = Find(static_cast<uint64>(id));
        if (item == nullptr) {
            return Result<usize>::Failure(ErrorCode::NotFound);
        }

        out = Read(*item);
        return Result<usize>::Success(item->lane);
    }

    Result<void> MoveItems(Span<const TrackItemPlace> places, EditChange change) noexcept override {
        if (failMoves) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (change == EditChange::Final && failFinals > 0) {
            --failFinals;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const TrackItemPlace& place : places) {
            if (Find(static_cast<uint64>(place.id)) == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }
        }

        for (const TrackItemPlace& place : places) {
            for (FakeItem& item : items) {
                if (item.id == place.id) {
                    item.start = place.start;
                    item.end = place.end;
                }
            }
        }

        ++revision;
        finals += change == EditChange::Final ? 1 : 0;
        return Result<void>::Success();
    }

    Result<void> RemoveItems(Span<const TrackItemId> removed) noexcept override {
        for (const TrackItemId id : removed) {
            for (usize i = 0; i < items.Size(); ++i) {
                if (items[i].id == id) {
                    (void)items.TryRemoveAt(i);
                    break;
                }
            }
        }

        ++revision;
        return Result<void>::Success();
    }

    static TrackItem Read(const FakeItem& item) noexcept {
        TrackItem read;
        read.id = item.id;
        read.kind = item.kind;
        read.start = item.start;
        read.end = item.end;
        read.readOnly = item.readOnly;
        read.name = Text::FromValue("Bar");
        return read;
    }

    Array<FakeItem> items;
    usize laneCount = 4;
    usize readOnlyLane = 3;
    uint64 revision = 1;
    int32 reads = 0;
    int32 finals = 0;
    bool failMoves = false;
    // 다음 확정 쓰기를 이만큼 거절한다.
    int32 failFinals = 0;
};

// 400×60 픽셀에 0–10초, 10 fps다: 1초 = 40 px, 한 프레임 = 4 px. 20 px 행 넷 가운데 셋이 보인다.
// 행 0: 막대 1(1–4초)과 막대 2(5–6초). 행 1: 키 10(1초)·11(2초)·12(3초). 행 2: 읽기 전용 막대
// 3(1–2초).
struct TrackBench {
    SystemAllocator allocator;
    Application app{allocator};
    EditLog log;
    FakeTracks tracks{allocator};
    SharedPtr<TimeScale> scale;
    SharedPtr<TrackLaneView> view;

    bool Make() noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto axis = SharedPtr<TimeScale>::TryMake(allocator, allocator);
        if (!shaper || !host || !axis || !tracks.Bar(1, 0, 1, 4) || !tracks.Bar(2, 0, 5, 6) ||
            !tracks.Key(10, 1, 1) || !tracks.Key(11, 1, 2) || !tracks.Key(12, 1, 3) ||
            !tracks.Bar(3, 2, 1, 2, true)) {
            return false;
        }

        scale = axis.Value();
        auto made = SharedPtr<TrackLaneView>::TryMake(allocator, allocator, shaper.Value());
        if (!made ||
            !scale->SetFormat({TimeDisplay::Frames, FrameRate::TryCreate(10, 1).Value()}) ||
            !scale->SetRange({0, 10}) ||
            !made.Value()->Initialize(
                {.scale = scale, .source = &tracks, .fontSize = 8, .listener = &log}) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        app.SetRoot(host.Value());
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 60}, {}), 1));
    }

    bool Send(PointerEventType type, Vec2 at, input::MouseButton button = input::MouseButton::Left,
              float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.button = button;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event)) && Paint();
    }

    bool Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        return Send(PointerEventType::Down, at, button) && Send(PointerEventType::Up, at, button);
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Send(PointerEventType::Down, from) && Send(PointerEventType::Move, to) &&
               Send(PointerEventType::Up, to);
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Tap(input::Key key) noexcept {
        return Key(key) && Key(key, false) && Paint();
    }

    bool Selected(uint64 id) const noexcept {
        return view->IsSelected(TrackItemId{id});
    }

    double Start(uint64 id) const noexcept {
        const FakeItem* item = tracks.Find(id);
        return item ? item->start : -1;
    }

    double End(uint64 id) const noexcept {
        const FakeItem* item = tracks.Find(id);
        return item ? item->end : -1;
    }
};

TEST(ToolElements_TrackLaneViewSelects) {
    TrackBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.view->VisibleLaneCount() == 3);
    // 막대의 몸·끝과 키, 빈 곳이다.
    CHECK((bench.view->HitTest({100, 10}) == TrackHit{TrackItemId{1}, TrackItemPart::Body}));
    CHECK((bench.view->HitTest({41, 10}) == TrackHit{TrackItemId{1}, TrackItemPart::Start}));
    CHECK((bench.view->HitTest({159, 10}) == TrackHit{TrackItemId{1}, TrackItemPart::End}));
    CHECK((bench.view->HitTest({82, 30}) == TrackHit{TrackItemId{11}, TrackItemPart::Body}));
    CHECK((bench.view->HitTest({180, 10}) == TrackHit{}));
    // 읽기 전용 막대는 자르지 못하므로 끝이 없다.
    CHECK((bench.view->HitTest({41, 50}) == TrackHit{TrackItemId{3}, TrackItemPart::Body}));

    int32 changed = 0;
    bench.view->SetOnSelectionChanged(
        TrackLaneView::ChangedHandler::CreateLambda([&changed]() noexcept { ++changed; }));
    REQUIRE(bench.Click({100, 10}));
    CHECK(bench.Selected(1) && bench.view->SelectedCount() == 1 && changed == 1);
    // 수정 키는 더하기와 뒤집기다.
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Click({80, 30}));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    CHECK(bench.Selected(1) && bench.Selected(11));
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Click({100, 10}));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(!bench.Selected(1) && bench.Selected(11));
    // 빈 곳을 누르면 지운다.
    REQUIRE(bench.Click({300, 30}));
    CHECK(bench.view->SelectedCount() == 0);

    // 상자에 가운데가 든 키와 닿은 막대다.
    REQUIRE(bench.Drag({60, 38}, {125, 12}));
    CHECK(bench.view->SelectedCount() == 3 && bench.Selected(1) && bench.Selected(11) &&
          bench.Selected(12));

    // 보이지 않는 행까지 모두 고르고 푼다.
    REQUIRE(bench.tracks.Key(20, 3, 1) && bench.Paint());
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Tap(input::Key::A));
    CHECK(bench.view->SelectedCount() == 7);
    REQUIRE(bench.Tap(input::Key::D));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(bench.view->SelectedCount() == 0 && bench.log.begun == 0);
    CHECK(bench.view->Select(TrackItemId{99}, SelectMode::Replace).Error() == ErrorCode::NotFound);
}

TEST(ToolElements_TrackLaneViewMovesTogether) {
    TrackBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(TrackItemId{1}, SelectMode::Add));
    REQUIRE(bench.view->Select(TrackItemId{12}, SelectMode::Add));
    REQUIRE(bench.view->Select(TrackItemId{3}, SelectMode::Add));
    // 문턱보다 짧으면 옮기지 않는다.
    REQUIRE(bench.Drag({100, 10}, {103, 10}));
    CHECK(bench.Start(1) == 1 && bench.log.begun == 0);
    // 이미 고른 막대를 끌면 함께 간다. 41 px = 1.025초 → 1초다. 읽기 전용은 그대로다.
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {141, 10}));
    CHECK(bench.view->IsDragging() && bench.log.open && bench.tracks.finals == 0);
    CHECK(Near(bench.Start(1), 2) && Near(bench.End(1), 5) && Near(bench.Start(12), 4));
    REQUIRE(bench.Send(PointerEventType::Up, {141, 10}));
    CHECK(!bench.log.open && bench.log.begun == 1 && bench.log.kept == 1);
    CHECK(bench.tracks.finals == 1 && bench.Start(3) == 1);

    // Esc와 잃은 capture는 처음 자리로 돌린다.
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {180, 10}));
    CHECK(Near(bench.Start(1), 4));
    REQUIRE(bench.Tap(input::Key::Escape));
    CHECK(Near(bench.Start(1), 2) && Near(bench.Start(12), 4) && bench.log.kept == 1);
    CHECK(!bench.log.open && bench.Selected(1));
    REQUIRE(bench.Send(PointerEventType::Up, {180, 10}));
    REQUIRE(bench.Send(PointerEventType::Down, {100, 10}));
    REQUIRE(bench.Send(PointerEventType::Move, {180, 10}));
    bench.view->OnPointerCaptureLost(PointerSource::Mouse, 0, 0);
    CHECK(Near(bench.Start(1), 2) && !bench.log.open && bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneViewTrimsBars) {
    TrackBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(TrackItemId{1}, SelectMode::Add));
    REQUIRE(bench.view->Select(TrackItemId{2}, SelectMode::Add));
    REQUIRE(bench.view->Select(TrackItemId{11}, SelectMode::Add));
    CHECK(bench.view->QueryMouseCursor({159, 10}) == input::MouseCursor::ResizeHorizontal);
    // 고른 막대의 끝을 함께 자른다. 키는 그대로다.
    REQUIRE(bench.Drag({159, 10}, {179, 10}));
    CHECK(Near(bench.End(1), 4.5) && Near(bench.End(2), 6.5) && bench.Start(1) == 1);
    CHECK(bench.Start(11) == 2 && bench.log.begun == 1);
    // 한 프레임보다 짧아지지 않는다.
    REQUIRE(bench.Drag({41, 10}, {390, 10}));
    CHECK(Near(bench.Start(1), 4.4) && Near(bench.Start(2), 6.4));
}

TEST(ToolElements_TrackLaneViewRemovesOverlappedKeys) {
    TrackBench bench;
    REQUIRE(bench.Make());
    // 같은 시간의 다른 행 키는 남는다.
    REQUIRE(bench.tracks.Key(20, 0, 2) && bench.Paint());
    REQUIRE(bench.Drag({40, 30}, {80, 30}));
    CHECK(Near(bench.Start(10), 2) && bench.tracks.Find(11) == nullptr);
    CHECK(bench.tracks.Find(20) != nullptr && bench.tracks.Find(12) != nullptr);
    CHECK(bench.log.begun == 1 && bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneViewKeepsKeysThatWereAlreadyTogether) {
    TrackBench bench;
    REQUIRE(bench.Make());
    // 처음부터 붙어 있던 키 21과 읽기 전용 키 22다.
    REQUIRE(bench.tracks.Key(21, 1, 1.00005));
    REQUIRE(bench.tracks.Add({TrackItemId{22}, 1, TrackItemKind::Key, 2, 2, true}));
    REQUIRE(bench.Paint());
    REQUIRE(bench.view->Select(TrackItemId{10}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{21}, SelectMode::Add));
    REQUIRE(bench.Drag({40, 30}, {80, 30}));
    CHECK(Near(bench.Start(10), 2) && Near(bench.Start(21), 2));
    CHECK(bench.tracks.Find(11) == nullptr && bench.tracks.Find(22) != nullptr);
    CHECK(bench.log.kept == 1);
}

TEST(ToolElements_TrackLaneViewDragSurvivesOutsideChanges) {
    TrackBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->Select(TrackItemId{10}, SelectMode::Replace));
    REQUIRE(bench.view->Select(TrackItemId{12}, SelectMode::Add));
    REQUIRE(bench.Send(PointerEventType::Down, {40, 30}));
    REQUIRE(bench.Send(PointerEventType::Move, {50, 30}));
    // 끄는 동안 하나가 사라져도 나머지는 따라온다.
    const TrackItemId gone{12};
    REQUIRE(bench.tracks.RemoveItems({&gone, 1}));
    REQUIRE(bench.Send(PointerEventType::Move, {60, 30}));
    CHECK(Near(bench.Start(10), 1.5));
    // 다른 포인터는 끌기를 움직이거나 끝내지 않는다.
    PointerEvent other{PointerEventType::Up, {200, 30}};
    other.pointerId = 3;
    other.source = PointerSource::Touch;
    CHECK(bench.view->OnPointerEvent(other).handled);
    bench.view->OnPointerCaptureLost(PointerSource::Touch, 0, 3);
    CHECK(bench.view->IsDragging() && Near(bench.Start(10), 1.5));
    REQUIRE(bench.Send(PointerEventType::Up, {60, 30}));
    CHECK(Near(bench.Start(10), 1.5) && bench.log.kept == 1);

    // 제자리로 돌려놓으면 기록하지 않는다.
    REQUIRE(bench.Send(PointerEventType::Down, {60, 30}));
    REQUIRE(bench.Send(PointerEventType::Move, {100, 30}));
    REQUIRE(bench.Send(PointerEventType::Up, {60, 30}));
    CHECK(Near(bench.Start(10), 1.5) && bench.log.kept == 1 && bench.log.dropped == 1);

    // 확정만 실패해도 처음 자리로 돌리고 묶음을 버린다.
    bench.tracks.failFinals = 1;
    REQUIRE(bench.Drag({60, 30}, {68, 30}));
    CHECK(Near(bench.Start(10), 1.5) && bench.log.kept == 1 && bench.log.dropped == 2);
}

TEST(ToolElements_TrackLaneViewKeyboard) {
    TrackBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Click({80, 30}));
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Tap(input::Key::Right));
    CHECK(Near(bench.Start(11), 2.1));
    REQUIRE(bench.Tap(input::Key::Left));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(Near(bench.Start(11), 2) && bench.log.begun == 2 && bench.log.kept == 2);

    // 옮기지 못하면 되돌리고 묶음을 버린다.
    bench.tracks.failMoves = true;
    CHECK(bench.view->NudgeSelected(1).Error() == ErrorCode::OutOfMemory);
    CHECK(Near(bench.Start(11), 2) && !bench.log.open && bench.log.kept == 2);
    bench.tracks.failMoves = false;

    // 읽기 전용은 지우지 않고, 그것뿐이면 묶음도 열지 않는다.
    REQUIRE(bench.view->Select(TrackItemId{3}, SelectMode::Add));
    REQUIRE(bench.Tap(input::Key::Delete));
    CHECK(bench.tracks.Find(11) == nullptr && bench.tracks.Find(3) != nullptr);
    CHECK(bench.view->SelectedCount() == 1 && bench.log.begun == 4);
    REQUIRE(bench.view->DeleteSelected());
    CHECK(bench.log.begun == 4);
}

TEST(ToolElements_TrackLaneViewScrollsAndZooms) {
    TrackBench bench;
    REQUIRE(bench.Make());
    int32 scrolled = 0;
    bench.view->SetOnScrolled(
        TrackLaneView::ChangedHandler::CreateLambda([&scrolled]() noexcept { ++scrolled; }));
    // 80 px 가운데 60 px이 보인다.
    CHECK(Near(bench.view->MaxScrollOffset(), 20));
    REQUIRE(bench.Send(PointerEventType::Wheel, {100, 10}, input::MouseButton::Left, -1));
    CHECK(Near(bench.view->ScrollOffset(), 20) && scrolled == 1);
    CHECK(bench.view->HitTest({80, 10}).id == TrackItemId{11});
    // 끝에서는 더 알리지 않는다.
    REQUIRE(bench.Send(PointerEventType::Wheel, {100, 10}, input::MouseButton::Left, -1));
    CHECK(scrolled == 1);
    // 밖에서 정한 자리는 알리지 않는다.
    bench.view->SetScrollOffset(5);
    REQUIRE(bench.Paint());
    CHECK(Near(bench.view->ScrollOffset(), 5) && scrolled == 1);
    CHECK(bench.view->VisibleLaneCount() == 4);
    // 행이 줄면 자리도 줄인다.
    bench.tracks.laneCount = 3;
    ++bench.tracks.revision;
    bench.view->Refresh();
    CHECK(bench.view->ScrollOffset() == 0);

    // Ctrl+휠은 커서를 중심으로 확대하고 오른쪽 끌기는 민다.
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Send(PointerEventType::Wheel, {200, 10}, input::MouseButton::Left, 1));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(Near(bench.scale->Range().min, 1) && Near(bench.scale->Range().max, 9));
    REQUIRE(bench.Send(PointerEventType::Down, {200, 10}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Move, {250, 10}, input::MouseButton::Right));
    REQUIRE(bench.Send(PointerEventType::Up, {250, 10}, input::MouseButton::Right));
    CHECK(Near(bench.scale->Range().min, 0) && Near(bench.scale->Range().max, 8));
}

TEST(ToolElements_TrackLaneViewFollowsSource) {
    TrackBench bench;
    REQUIRE(bench.Make());
    TrackHit clicked;
    double time = -1;
    bench.view->SetOnRightClick(TrackLaneView::ClickHandler::CreateLambda(
        [&](const PointerEvent&, double at, const TrackHit& hit) noexcept {
            time = at;
            clicked = hit;
        }));
    REQUIRE(bench.Click({100, 10}, input::MouseButton::Right));
    CHECK(clicked.id == TrackItemId{1} && Near(time, 2.5) && bench.Selected(1));

    // 바뀌지 않은 소스는 다시 읽지 않는다.
    const int32 reads = bench.tracks.reads;
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    CHECK(bench.tracks.reads == reads);
    // 사라진 항목은 선택에서도 빠진다.
    const TrackItemId gone[] = {TrackItemId{1}};
    REQUIRE(bench.tracks.RemoveItems(gone));
    bench.view->Refresh();
    REQUIRE(bench.Paint());
    CHECK(bench.view->SelectedCount() == 0);
    CHECK(bench.view->HitTest({100, 10}).id == TrackItemId::None);

    bench.view->SetSource(nullptr);
    REQUIRE(bench.Paint());
    CHECK(bench.view->VisibleLaneCount() == 0 && bench.view->MaxScrollOffset() == 0);
    CHECK(bench.view->SelectAll() && bench.view->DeleteSelected() && bench.view->NudgeSelected(1));
    CHECK(bench.view->Initialize({.scale = bench.scale}).Error() == ErrorCode::AlreadyExists);
}

} // namespace track_lane_view_tests

} // namespace rocks::ui
