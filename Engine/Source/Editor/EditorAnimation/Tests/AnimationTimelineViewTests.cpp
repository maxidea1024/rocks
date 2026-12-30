#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionCurveEditing.h"
#include "../Private/Composition/AnimationCompositionEventEditing.h"
#include "../Private/Composition/AnimationCompositionRows.h"
#include "../Private/Composition/AnimationCompositionTracks.h"
#include "../Private/Curves/AnimationCurveTracks.h"
#include "../Private/Events/AnimationEventTracks.h"
#include "../Private/Timeline/AnimationTimelineRowCell.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "../Private/Timeline/AnimationTimelineRowStack.h"
#include "../Private/Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEditorTestBench.h"

#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 타임라인 화면 시험이다(Docs/Design/AnimationComposition 13.14.5절). 실제 컴포지션 에셋에 물려
// 포인터로 다룬다.
namespace animation_timeline_view_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_editor_test_support;
using Kind = AnimationTimelineItemKind;

namespace {

constexpr usize Header = 0;
constexpr usize Base = 1;
constexpr usize Upper = 2;
// 트랙 다음의 줄이다: Events 머리 줄, 이벤트 트랙 하나, Curves 머리 줄.
constexpr usize OtherRows = 3;

struct TimelineBench {
    TimelineBench() noexcept
        : tracks(assets.edits), eventEditing(assets.edits), eventTracks(eventEditing),
          curveEditing(assets.edits), curveTracks(curveEditing), rows(screen.allocator) {
        ready = assets.ready && Make();
    }

    ~TimelineBench() noexcept {
        if (view) {
            view->Release();
        }
    }

    bool Make() noexcept {
        auto made = SharedPtr<AnimationTimelineView>::TryMake(screen.allocator, screen.allocator);
        if (!made) {
            return false;
        }

        view = made.Value();
        view->SetOnOptionsChanged(AnimationTimelineView::OptionsHandler::CreateLambda(
            [this](const AnimationTimelineOptions& options) noexcept {
                ++optionChanges;
                shown = options;
            }));
        view->SetOnTimeChanged(AnimationTimelineView::TimeHandler::CreateLambda(
            [this](double time, bool evaluate) noexcept {
                ++timeChanges;
                lastTime = time;
                evaluates = evaluate;
            }));
        if (!ConnectAnimationCompositionRows(rows, assets.edits, tracks, eventTracks,
                                             curveTracks) ||
            !view->Initialize({.source = &rows,
                               .listener = &rows,
                               .shaper = screen.MakeShaper(),
                               .platform = BlendWindowBench::Clipboard(),
                               .preferences = &preferences})) {
            return false;
        }

        view->SetTimeline(assets.edits.Stored().Length(),
                          Optional<FrameRate>(assets.edits.TimelineRate()));
        return screen.SetRoot(view) && Refresh();
    }

    // 프레임 하나가 지난 것과 같다.
    bool Refresh() noexcept {
        view->Update();
        return screen.Paint();
    }

    AnimationTimelineRowCell& Cell(usize lane) const noexcept {
        AnimationTimelineRowCell* const cell = view->Rows()->FindCell(lane);
        CHECK(cell != nullptr);
        return *cell;
    }

    ui::TrackLaneView& Lanes() const noexcept {
        return view->Lanes();
    }

    static Vec2 At(const ui::Element& element, float x, float y) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply({geometry.size.x * x, geometry.size.y * y});
    }

    // lane 줄에서 time초인 창 좌표다. height는 줄 안의 비율이다.
    Vec2 At(double time, usize lane, float height) const noexcept {
        const ui::Geometry& geometry = Lanes().GetGeometry();
        const Interval<double>& range = view->Scale().Range();
        const float x =
            static_cast<float>((time - range.min) / (range.max - range.min)) * geometry.size.x;
        float y = static_cast<float>(-Lanes().ScrollOffset());
        for (usize above = 0; above < lane; ++above) {
            y += tracks.LaneAt(above).height;
        }

        return geometry.render.Apply({x, y + tracks.LaneAt(lane).height * height});
    }

    CompositionBench assets;
    GridBenchBase screen;
    AnimationCompositionTracks tracks;
    AnimationCompositionEventEditing eventEditing;
    AnimationEventTracks eventTracks;
    AnimationCompositionCurveEditing curveEditing;
    AnimationCurveTracks curveTracks;
    AnimationTimelineRowStack rows;
    AnimationTimelinePreferences preferences;
    SharedPtr<AnimationTimelineView> view;
    AnimationTimelineOptions shown{};
    int32 optionChanges = 0;
    int32 timeChanges = 0;
    double lastTime = -1.0;
    bool evaluates = false;
    bool ready = false;
};

} // namespace

// 줄 이름은 트랙의 줄과 높이와 자리가 같다.
TEST(EditorAnimation_TimelineViewLinesUpNamesAndTracks) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.optionChanges == 1 && bench.shown == AnimationTimelineOptions{});
    REQUIRE(bench.view->Rows()->CellCount() == 3 + OtherRows);
    const float tracksTop = bench.Lanes().GetGeometry().render.Apply({0, 0}).y;
    float top = tracksTop;
    for (usize lane = 0; lane < 3; ++lane) {
        const ui::Geometry& geometry = bench.Cell(lane).GetGeometry();
        CHECK(Near(geometry.render.Apply({0, 0}).y, top));
        CHECK(Near(geometry.size.y, bench.tracks.LaneAt(lane).height));
        top += bench.tracks.LaneAt(lane).height;
    }

    CHECK(bench.Cell(Header).Arrow()->GetVisibility() == ui::Visibility::Visible);
    CHECK(bench.Cell(Base).Arrow()->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(ShowsAs(bench.Cell(Upper).Row().name, "DefaultGroup.UpperBody"));
}

TEST(EditorAnimation_TimelineViewCollapsesAndFilters) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.screen.Click(bench.At(*bench.Cell(Header).Arrow(), 0.5f, 0.5f)));
    REQUIRE(bench.Refresh());
    CHECK(bench.tracks.LaneCount() == 1 && bench.view->Rows()->CellCount() == 1 + OtherRows);
    REQUIRE(bench.screen.Click(bench.At(*bench.Cell(Header).Arrow(), 0.5f, 0.5f)));
    REQUIRE(bench.Refresh());
    CHECK(bench.tracks.LaneCount() == 3);

    // 거른 줄은 비우면 돌아온다.
    REQUIRE(bench.tracks.SetFilter("Upper"));
    REQUIRE(bench.Refresh());
    CHECK(!bench.tracks.LaneOfTrack(0).HasValue() && bench.tracks.LaneOfTrack(1).HasValue());
    bench.tracks.ShowAllRows();
    REQUIRE(bench.Refresh());
    CHECK(bench.tracks.LaneCount() == 3 && bench.view->Rows()->CellCount() == 3 + OtherRows);
}

// 막대를 끌면 놓을 때 한 단계로 쓰고, Esc를 누르면 그대로다.
TEST(EditorAnimation_TimelineViewDragsASegment) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Order(0, "Walk,Run,Jog"));
    const usize steps = bench.assets.History().UndoCount();
    const Vec2 walk = bench.At(0.5, Base, 0.25f);
    REQUIRE(bench.screen.Down(walk));
    REQUIRE(bench.screen.MoveTo(bench.At(1.0, Base, 0.25f)));
    REQUIRE(bench.screen.MoveTo(bench.At(2.0, Base, 0.25f)));
    CHECK(bench.Lanes().IsDragging() && bench.assets.History().UndoCount() == steps);
    CHECK(bench.assets.Order(0, "Run,Walk,Jog"));
    // 끄는 동안에는 휠로 밀리지 않는다.
    const double offset = bench.Lanes().ScrollOffset();
    ui::PointerEvent wheel{ui::PointerEventType::Wheel, bench.At(bench.Cell(Base), 0.5f, 0.5f)};
    wheel.wheel = -1.0f;
    CHECK(bench.view->Rows()->OnPointerEvent(wheel).handled &&
          bench.Lanes().ScrollOffset() == offset);
    REQUIRE(bench.screen.Up(bench.At(2.0, Base, 0.25f)));
    CHECK(bench.assets.History().UndoCount() == steps + 1);
    CHECK(bench.assets.Order(0, "Run,Walk,Jog") && !bench.Lanes().IsDragging());

    REQUIRE(bench.screen.Down(bench.At(0.5, Base, 0.25f)));
    REQUIRE(bench.screen.MoveTo(bench.At(2.2, Base, 0.25f)));
    CHECK(bench.Lanes().IsDragging());
    REQUIRE(bench.screen.Key(input::Key::Escape));
    CHECK(!bench.Lanes().IsDragging() && bench.assets.Order(0, "Run,Walk,Jog"));
    REQUIRE(bench.screen.Up(bench.At(2.2, Base, 0.25f)));
    CHECK(bench.assets.History().UndoCount() == steps + 1);
}

// 현재 시간은 0과 길이 사이다. 칸은 고른 표시로 보인다.
TEST(EditorAnimation_TimelineViewCurrentTime) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineView& view = *bench.view;
    view.SetCurrentTime(1.5);
    CHECK(Near(view.CurrentTime(), 1.5) && bench.timeChanges == 0);
    CHECK(Near(view.TimeBox()->Value(), 45.0));
    REQUIRE(bench.preferences.SetDisplay(ui::TimeDisplay::Seconds));
    REQUIRE(bench.Refresh());
    CHECK(Near(view.TimeBox()->Value(), 1.5) && bench.optionChanges == 2);

    view.SetCurrentTime(99.0);
    CHECK(Near(view.CurrentTime(), 2.5));
    view.SetCurrentTime(-1.0);
    CHECK(view.CurrentTime() == 0.0);

    // 눈금 줄을 긁으면 알린다. 여유에서도 길이를 넘지 않는다.
    const ui::Element& ruler = *view.Ruler();
    REQUIRE(bench.screen.Down(bench.At(ruler, 0.5f, 0.8f)));
    REQUIRE(bench.screen.MoveTo(bench.At(ruler, 0.6f, 0.8f)));
    CHECK(bench.timeChanges > 0 && Near(bench.lastTime, view.CurrentTime()) &&
          view.CurrentTime() > 1.0);
    REQUIRE(bench.screen.MoveTo(bench.At(ruler, 0.999f, 0.8f)));
    CHECK(Near(view.CurrentTime(), 2.5));
    REQUIRE(bench.screen.Up(bench.At(ruler, 0.999f, 0.8f)));
    CHECK(bench.evaluates && !view.IsScrubbing());
    // 가운데 단추는 자세를 그대로 두라고 알린다.
    const auto middle = [&bench, &ruler](ui::PointerEventType type, float x) noexcept {
        return bench.screen.Send(type, bench.At(ruler, x, 0.8f), input::MouseButton::Middle);
    };
    REQUIRE(middle(ui::PointerEventType::Down, 0.5f) && middle(ui::PointerEventType::Move, 0.9f));
    CHECK(view.IsScrubbing() && !bench.evaluates && Near(bench.lastTime, view.CurrentTime()));
    REQUIRE(middle(ui::PointerEventType::Up, 0.9f));

    // 컴포지션이 짧아지면 끝으로 온다. 사용자가 옮긴 것이 아니라 알리지 않는다.
    const int32 changes = bench.timeChanges;
    view.SetTimeline(1.0, Optional<FrameRate>(bench.assets.edits.TimelineRate()));
    CHECK(Near(view.CurrentTime(), 1.0) && bench.timeChanges == changes);
    // 프레임 속도를 모르면 초로 보인다.
    REQUIRE(bench.preferences.SetDisplay(ui::TimeDisplay::Frames));
    view.SetTimeline(1.0, {});
    REQUIRE(bench.Refresh());
    CHECK(view.Scale().Format().display == ui::TimeDisplay::Seconds);
}

// 칸에 치는 동안 표시가 바뀌면 확정한 뒤에 따라간다. 치던 프레임 번호가 초로 읽히지 않는다.
TEST(EditorAnimation_TimelineViewKeepsTheUnitWhileTyping) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineView& view = *bench.view;
    REQUIRE(bench.screen.Click(bench.At(*view.TimeBox(), 0.5f, 0.5f)));
    REQUIRE(view.TimeBox()->IsEditing());
    REQUIRE(bench.preferences.SetDisplay(ui::TimeDisplay::Seconds));
    REQUIRE(bench.Refresh());
    CHECK(view.Scale().Format().display == ui::TimeDisplay::Frames && bench.optionChanges == 1);
    REQUIRE(bench.screen.Key(input::Key::LeftControl) && bench.screen.Key(input::Key::A) &&
            bench.screen.Key(input::Key::A, false) &&
            bench.screen.Key(input::Key::LeftControl, false));
    REQUIRE(bench.screen.app.RouteKey(0, input::InputEvent::Text('4')) &&
            bench.screen.app.RouteKey(0, input::InputEvent::Text('5')));
    REQUIRE(bench.screen.Key(input::Key::Enter) && bench.screen.Key(input::Key::Enter, false));
    CHECK(Near(view.CurrentTime(), 1.5));

    // 확정해도 칸이 초점을 가진 채면 아직 치는 중일 수 있다. 트랙으로 옮긴다.
    REQUIRE(bench.screen.app.SetFocus(0, bench.Lanes()) && bench.Refresh());
    CHECK(view.Scale().Format().display == ui::TimeDisplay::Seconds && bench.optionChanges == 2);
    CHECK(Near(view.CurrentTime(), 1.5) && Near(view.TimeBox()->Value(), 1.5));
}

// 칸에 들어갔다 나오기만 하면 옮기지 않는다. 프레임 사이의 시간이 잘리지 않는다.
TEST(EditorAnimation_TimelineViewTimeBoxKeepsAnUntouchedTime) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineView& view = *bench.view;
    constexpr double BetweenFrames = 1.51;
    view.SetCurrentTime(BetweenFrames);
    REQUIRE(bench.Refresh() && bench.screen.Click(bench.At(*view.TimeBox(), 0.5f, 0.5f)));
    REQUIRE(view.TimeBox()->IsEditing());
    REQUIRE(bench.screen.app.SetFocus(0, bench.Lanes()) && bench.Refresh());
    CHECK(view.CurrentTime() == BetweenFrames && bench.timeChanges == 0);
}

// 아래 줄에 붙인 것은 Options 왼쪽에 보이고, 놓으면 떨어진다.
TEST(EditorAnimation_TimelineViewFooter) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    const auto box = [&bench]() noexcept {
        auto made = SharedPtr<ui::SizeBox>::TryMake(bench.screen.allocator, bench.screen.allocator);
        CHECK(made);
        if (made) {
            CHECK(made.Value()->SetWidthOverride(40.0f) && made.Value()->SetHeightOverride(10.0f));
        }

        return made ? made.Value() : SharedPtr<ui::SizeBox>();
    };
    const SharedPtr<ui::SizeBox> first = box();
    const SharedPtr<ui::SizeBox> second = box();
    REQUIRE(first && second && bench.view->SetFooter(first) && bench.Refresh());
    const Vec2 end = bench.At(*first, 1.0f, 0.5f);
    // Options 왼쪽의 남는 폭을 모두 받는다.
    CHECK(first->GetGeometry().size.x > 40.0f);
    CHECK(end.x <= bench.At(*bench.view->OptionsButton(), 0.0f, 0.5f).x);
    REQUIRE(bench.view->SetFooter(second) && bench.Refresh());
    CHECK(first->Parent() == nullptr && second->Parent() != nullptr);
    bench.view->Release();
    CHECK(second->Parent() == nullptr);
}

TEST(EditorAnimation_TimelineViewZoomsToTheLength) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    AnimationTimelineView& view = *bench.view;
    Interval<double> range = view.Scale().Range();
    CHECK(range.min < 0.0 && range.max > 2.5 && range.max < 3.0);
    // 이미 길이가 있으면 확대를 바꾸지 않는다.
    view.SetTimeline(4.0, Optional<FrameRate>(bench.assets.edits.TimelineRate()));
    CHECK(view.Scale().Range().max == range.max);
    view.RevealTime(3.8);
    CHECK(view.Scale().Range().Contains(3.8));
    CHECK(Near(view.Scale().Range().max - view.Scale().Range().min, range.max - range.min));
    range = view.Scale().Range();
    view.RevealTime(3.7);
    CHECK(view.Scale().Range().min == range.min);

    // 비었던 컴포지션에 처음 놓으면 다시 맞춘다.
    view.SetTimeline(0.0, {});
    view.ZoomToFit();
    CHECK(Near(view.Scale().Range().min, 0.0) && Near(view.Scale().Range().max, 1.0));
    view.SetTimeline(6.0, {});
    CHECK(view.Scale().Range().max > 6.0);
}

// Options 메뉴는 사용자 설정을 바꾸고, 화면은 바로 따라간다.
TEST(EditorAnimation_TimelineViewOptionsMenu) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    ui::ComboButton& options = *bench.view->OptionsButton();
    const auto row = [&](StringView text) noexcept -> ui::MenuRow* {
        CHECK(options.Open());
        CHECK(bench.screen.Paint());
        return BlendWindowBench::FindRow(options.MenuContent(), text);
    };
    ui::MenuRow* const segments = row("Segments");
    REQUIRE(segments != nullptr);
    segments->Invoke();
    CHECK(!bench.preferences.Options().snapsToSegments && !bench.shown.snapsToSegments);
    CHECK(bench.optionChanges == 2);
    ui::MenuRow* const seconds = row("Seconds");
    REQUIRE(seconds != nullptr);
    seconds->Invoke();
    CHECK(bench.shown.display == ui::TimeDisplay::Seconds);
    CHECK(bench.view->Scale().Format().display == ui::TimeDisplay::Seconds);
    // 이벤트에 붙는 것은 처음에 꺼져 있다.
    CHECK(!bench.shown.snapsToEvents);
    ui::MenuRow* const events = row("Events");
    REQUIRE(events != nullptr);
    events->Invoke();
    CHECK(bench.preferences.Options().snapsToEvents && bench.shown.snapsToEvents);
}

// 커브의 표시는 Options 메뉴가 아니라 커브 줄의 메뉴에 있다.
TEST(EditorAnimation_TimelineViewCurveOptions) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    ui::ComboButton& options = *bench.view->OptionsButton();
    REQUIRE(options.Open() && bench.screen.Paint());
    CHECK(BlendWindowBench::FindRow(options.MenuContent(), "Show Curve Keys") == nullptr);
    options.Close();
    auto context = ui::MenuContext::ForElement(bench.screen.allocator, options,
                                               bench.screen.MakeShaper(), options);
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), &options);
    bench.view->FillCurveOptions(menu);
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    ui::MenuRow* const row = BlendWindowBench::FindRow(panel.Value().Get(), "Show Curve Keys");
    REQUIRE(row != nullptr && !bench.shown.showsCurveKeys);
    row->Invoke();
    CHECK(bench.preferences.Options().showsCurveKeys && bench.shown.showsCurveKeys);
}

// Timing 줄의 메뉴다. 고른 것은 설정에 남고 바로 알린다.
TEST(EditorAnimation_TimelineViewTimingOptions) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    ui::ComboButton& options = *bench.view->OptionsButton();
    auto context = ui::MenuContext::ForElement(bench.screen.allocator, options,
                                               bench.screen.MakeShaper(), options);
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), &options);
    bench.view->FillTimingOptions(menu);
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    CHECK(bench.shown.timing == AnimationTimingOptions{});
    const auto turn = [&](StringView label) noexcept {
        ui::MenuRow* const row = BlendWindowBench::FindRow(panel.Value().Get(), label);
        if (row != nullptr) {
            row->Invoke();
        }

        return row != nullptr;
    };
    REQUIRE(turn("Sections") && turn("Ranged Event Ends") && turn("Show Numbers in Tracks"));
    const AnimationTimingOptions chosen{
        .showsSections = false, .showsEventEnds = false, .showsInTracks = true};
    CHECK(bench.shown.timing == chosen && bench.preferences.Options().timing == chosen);
    REQUIRE(turn("Events") && turn("Immediate Events") && turn("Sections"));
    CHECK(bench.shown.timing.showsSections && !bench.shown.timing.showsEvents &&
          !bench.shown.timing.showsImmediateEvents);
}

// 줄의 단추와 오른쪽 클릭은 같은 메뉴를 연다. 포인터가 줄 위에 있을 때만 단추가 보인다.
TEST(EditorAnimation_TimelineViewRowMenu) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    int32 filled = 0;
    int32 chosen = 0;
    uint32 number = AnimationCompositionDraft::NoId;
    bench.tracks.SetRowMenu(AnimationCompositionRowMenu::CreateLambda(
        [&](uint32 track, ui::MenuBuilder& menu) noexcept {
            ++filled;
            number = track;
            menu.AddEntry(Text(Invariant("Test Entry")), {.execute = Delegate<void()>::CreateLambda(
                                                              [&chosen]() noexcept { ++chosen; })});
            return Result<void>::Success();
        }));
    REQUIRE(bench.Refresh());
    AnimationTimelineRowCell& cell = bench.Cell(Upper);
    CHECK(cell.MenuButton()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(bench.screen.MoveTo(bench.At(cell, 0.5f, 0.5f)));
    CHECK(cell.MenuButton()->GetVisibility() == ui::Visibility::Visible);
    CHECK(bench.Cell(Header).MenuButton()->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(cell.MenuButton()->Open());
    CHECK(filled == 1 && number == bench.assets.edits.TrackNumber(1));
    cell.MenuButton()->Close();

    REQUIRE(bench.screen.Click(bench.At(bench.Cell(Base), 0.5f, 0.5f), input::MouseButton::Right));
    ui::MenuAnchor* const context = bench.view->Rows()->ContextMenu();
    REQUIRE(context->IsOpen());
    CHECK(filled == 2 && number == bench.assets.edits.TrackNumber(0));
    ui::MenuRow* const row = BlendWindowBench::FindRow(context->MenuContent(), "Test Entry");
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(chosen == 1);
    bench.tracks.SetRowMenu({});
}

// 화면보다 줄이 많으면 보이는 것만 만들고, 이름 위의 휠이 트랙을 넘긴다.
TEST(EditorAnimation_TimelineViewScrollsBothSides) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        for (uint32 index = 0; index < 40; ++index) {
            AnimationCompositionSlotTrack track(composition.slotTracks.GetAllocator());
            track.slot = composition.slotTracks[1].slot;
            if (!composition.slotTracks.TryPushBack(Move(track))) {
                return false;
            }
        }

        return true;
    }));
    REQUIRE(bench.Refresh());
    CHECK(bench.tracks.LaneCount() == 43 && bench.view->Rows()->CellCount() < 43);
    ui::PointerEvent wheel{ui::PointerEventType::Wheel, bench.At(bench.Cell(Base), 0.5f, 0.5f)};
    wheel.wheel = -1.0f;
    CHECK(bench.view->Rows()->OnPointerEvent(wheel).handled);
    CHECK(bench.Lanes().ScrollOffset() > 0.0);
    REQUIRE(bench.screen.Paint());
    CHECK(bench.view->Rows()->FindCell(Header) == nullptr);

    // 섹션과 이벤트와 커브의 줄까지 세어 마지막 줄이다.
    const usize last = bench.rows.LaneCount() - 1;
    bench.view->RevealLane(last);
    REQUIRE(bench.screen.Paint());
    CHECK(Near(bench.Lanes().ScrollOffset(), bench.Lanes().MaxScrollOffset()));
    CHECK(bench.view->Rows()->FindCell(last) != nullptr);
    // 더 넘길 곳이 없으면 부모에게 남긴다.
    CHECK(!bench.view->Rows()->OnPointerEvent(wheel).handled);
    bench.view->RevealLane(0);
    CHECK(bench.Lanes().ScrollOffset() == 0.0);
}

// 놓은 뒤에는 소스와 설정을 읽지 않는다.
TEST(EditorAnimation_TimelineViewReleases) {
    TimelineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.screen.Down(bench.At(0.5, Base, 0.25f)));
    REQUIRE(bench.screen.MoveTo(bench.At(2.0, Base, 0.25f)));
    REQUIRE(bench.Lanes().IsDragging());
    bench.view->Release();
    bench.view->Release();
    CHECK(bench.assets.Order(0, "Walk,Run,Jog") && !bench.assets.edits.IsEditing());
    REQUIRE(bench.preferences.SetDisplay(ui::TimeDisplay::Seconds));
    REQUIRE(bench.Refresh());
    CHECK(bench.optionChanges == 1 && bench.view->Rows()->CellCount() == 0);
    CHECK(bench.view->Initialize({}).Error() == ErrorCode::AlreadyExists);
}

} // namespace animation_timeline_view_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
