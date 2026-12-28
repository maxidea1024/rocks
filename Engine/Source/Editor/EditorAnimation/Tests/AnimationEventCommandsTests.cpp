#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Details/AnimationNamePicker.h"
#include "../Private/Events/AnimationEventCommands.h"
#include "../Private/Events/AnimationEventText.h"
#include "../Private/Timeline/AnimationTimelineRowCell.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Animation/ClipSource.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiFramework/Controls/SpinBox.h>

// 이벤트와 이벤트 트랙의 명령과 메뉴의 시험이다(Docs/Design/AnimationComposition
// 13.16.7·13.16.11절).
namespace animation_event_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;

constexpr usize Sounds = 5;
constexpr double Frame = 1.0 / 30.0;
constexpr StringView AddRow = "Add Event\xE2\x80\xA6";
constexpr StringView AddRangedRow = "Add Ranged Event\xE2\x80\xA6";
constexpr StringView ReplaceRow = "Replace with\xE2\x80\xA6";

// 트랙 Combat와 Sounds가 있다. 시간의 순서로 Combat의 Hit(1.5초), Sounds의 구간 Swing(1.75–2초)과
// Step(2.25초, 즉시)이다. 컴포지션은 2.5초다.
struct EventCommandsBench : CommandsBench {
    EventCommandsBench() noexcept {
        ready = ready && assets.Modify([this](AnimationComposition& composition) noexcept {
            ClipEvent swing;
            swing.name = assets.N("Swing");
            swing.time = 1.75f;
            swing.duration = 0.25f;
            swing.track = 1;
            swing.linkMethod = AnimationLinkMethod::Relative;
            swing.linkSlot = assets.N("UpperBody");
            ClipEvent step;
            step.name = assets.N("Step");
            step.time = 2.25f;
            step.track = 1;
            step.immediate = true;
            return composition.eventTracks.TryPushBack(assets.N("Sounds")).IsOk() &&
                   composition.events.TryPushBack(Move(swing)).IsOk() &&
                   composition.events.TryPushBack(Move(step)).IsOk();
        }) && Refresh();
        steps = ready ? Steps() : 0;
    }

    AnimationEventCommands& Commands() const noexcept {
        return *commands->Events();
    }

    Span<const ClipEvent> List() noexcept {
        return Draft().Events().Events();
    }

    Span<const Name> Tracks() noexcept {
        return Draft().Events().Tracks();
    }

    uint32 Number(uint32 event) noexcept {
        (void)assets.edits.Revision();
        return assets.edits.EventNumber(event);
    }

    uint32 TrackNumber(uint32 track) noexcept {
        (void)assets.edits.Revision();
        return assets.edits.EventTrackNumber(track);
    }

    // 고른 이벤트가 하나이고 그것이 이 값인지다.
    bool PicksEvent(StringView name, double time, int32 track, double tolerance = 1.0e-5) noexcept {
        for (uint32 index = 0; index < List().Size(); ++index) {
            const ClipEvent& event = List()[index];
            if (Picks(Event(index))) {
                return event.name == assets.N(name) && event.track == track &&
                       math::Abs(static_cast<double>(event.time) - time) <= tolerance;
            }
        }

        return false;
    }

    // 이 글을 클립보드에 두고 붙인다.
    bool PasteText(StringView text) noexcept {
        if (!TestClipboard::Write(text)) {
            return false;
        }

        commands->Run(GenericPasteCommand, false);
        return view == nullptr || Refresh();
    }

    // event를 source의 것으로 클립보드에 둔다.
    bool PutOnClipboard(AssetId source, std::initializer_list<const ClipEvent*> events) noexcept {
        AnimationCopiedEvents copied(screen.allocator);
        copied.source = source;
        for (const ClipEvent* const event : events) {
            auto copy = CloneClipEvent(*event, screen.allocator);
            if (!copy || !copied.events.TryPushBack(Move(copy.Value()))) {
                return false;
            }
        }

        StringBuilder<> text(screen.allocator);
        return WriteAnimationEventText(assets.Packages(), copied, text) &&
               TestClipboard::Write(text.View());
    }

    bool SelectAnd(ui::TrackItemId first, ui::TrackItemId second = ui::TrackItemId::None) noexcept {
        return Select(first, second) && OpenMenu(PlaceOf(first));
    }

    // 메뉴의 field번째 숫자 칸에 text를 친다.
    bool TypeField(usize field, StringView text) noexcept {
        auto* const box = Find<ui::SpinBox>(Menu().MenuContent(), field);
        if (box == nullptr) {
            return false;
        }

        const ui::Geometry& geometry = box->GetGeometry();
        return screen.Click(geometry.render.Apply(geometry.size * 0.5f)) && box->IsEditing() &&
               Type(text);
    }

    // 하위 메뉴 row를 열고 그 안의 이름 목록을 찾는다.
    AnimationNamePicker* OpenPicker(StringView row) noexcept {
        ui::MenuRow* const found = Row(row);
        if (found == nullptr || !found->IsEnabled() || !found->HasSubMenu() ||
            !found->OpenSubMenuFocused(0) || !screen.Paint()) {
            return nullptr;
        }

        return Find<AnimationNamePicker>(view->Parent());
    }

    usize steps = 0;
};

// ---- 복사와 붙이기 ----

TEST(EditorAnimation_EventCommandsCopyAndPaste) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    // 함께 고른 섹션은 넣지 않는다.
    REQUIRE(bench.Select(bench.Event(0), bench.Section(1)) && bench.Control(input::Key::C));
    CHECK(IsAnimationEventText(TestClipboard::Get().text.View()) && bench.Steps() == bench.steps);

    // 누른 줄이 이벤트의 줄이 아니면 첫 트랙이다.
    bench.view->SetCurrentTime(0.5);
    REQUIRE(bench.screen.Click(bench.At(0.2, EventsHeader, 0.5f)));
    CHECK(bench.view->LastPressedRow() == ui::TrackItemId::None);
    REQUIRE(bench.Focus() && bench.Control(input::Key::V));
    CHECK(bench.PicksEvent("Hit", 0.5, 0) && bench.Steps() == bench.steps + 1);

    // 이벤트의 줄을 눌렀으면 그 줄과 현재 시간이다.
    REQUIRE(bench.Undo() && bench.screen.Click(bench.At(0.2, Sounds, 0.5f)));
    CHECK(bench.view->LastPressedRow() == ToTrackItemId(Kind::EventTrack, bench.TrackNumber(1)));
    REQUIRE(bench.Focus() && bench.Control(input::Key::V));
    CHECK(bench.PicksEvent("Hit", 0.5, 1) && bench.List().Size() == 4);

    // 메뉴면 누른 줄과 시간이다.
    REQUIRE(bench.Undo() && bench.OpenMenu(bench.At(1.0, Sounds, 0.5f)) && bench.Invoke("Paste"));
    CHECK(bench.PicksEvent("Hit", 1.0, 1, 0.02));
    REQUIRE(bench.Undo() && bench.OpenMenu(bench.At(1.0, Sounds, 0.5f)) &&
            bench.Invoke("Paste at Original Time"));
    CHECK(bench.PicksEvent("Hit", 1.5, 1) && bench.notices == 0 && bench.assets.failures == 0);
}

TEST(EditorAnimation_EventCommandsPasteMany) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Event(0), bench.Event(1)));
    REQUIRE(bench.Control(input::Key::C));
    // 가장 위의 이벤트가 그 줄에 오고 모자란 트랙을 만든다. 한 단계다.
    bench.Commands().Paste({.track = Optional<uint32>(bench.TrackNumber(1)), .time = 0.0});
    REQUIRE(bench.Refresh() && bench.List().Size() == 5);
    CHECK(bench.Steps() == bench.steps + 1 && bench.Tracks().Size() == 3);
    CHECK(bench.List()[0].name == bench.assets.N("Hit") && bench.List()[0].time == 0.0f &&
          bench.List()[0].track == 1);
    CHECK(bench.List()[1].name == bench.assets.N("Swing") && Near(bench.List()[1].time, 0.25) &&
          bench.List()[1].track == 2);
    CHECK(bench.Lanes().SelectedCount() == 2 && bench.Lanes().IsSelected(bench.Event(0)) &&
          bench.Lanes().IsSelected(bench.Event(1)));
    REQUIRE(bench.Undo());
    CHECK(bench.Tracks().Size() == 2);

    // 끝을 넘으면 길이 안으로 맞춘다. 구간은 구간으로 남는다.
    bench.Commands().Paste({.track = {}, .time = 99.0});
    REQUIRE(bench.Refresh() && bench.List().Size() == 5);
    for (const ClipEvent& event : bench.List()) {
        CHECK(static_cast<double>(event.time) + static_cast<double>(event.duration) <=
              2.5 + 1.0e-5);
        CHECK((event.name == bench.assets.N("Swing")) == (event.duration > 0.0f));
    }

    // 없어진 트랙이면 아무 일도 없다.
    const usize steps = bench.Steps();
    bench.Commands().Paste({.track = Optional<uint32>(9999u), .time = 0.0});
    CHECK(bench.Steps() == steps && bench.notices == 0);
}

TEST(EditorAnimation_EventCommandsPasteLinks) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    const auto linked = [&](uint32 index) noexcept {
        const ClipEvent& event = bench.List()[index];
        return event.linkMethod == AnimationLinkMethod::Relative &&
               event.linkSlot == bench.assets.N("UpperBody");
    };
    // 같은 에셋이면 연결이 남는다.
    REQUIRE(bench.Select(bench.Event(1)) && bench.Control(input::Key::C));
    bench.Commands().Paste({.track = {}, .time = 0.0});
    REQUIRE(bench.Refresh() && bench.PicksEvent("Swing", 0.0, 0));
    CHECK(linked(0));
    REQUIRE(bench.Undo());

    // 다른 에셋의 것이면 슬롯만 비우지 않고 방법도 Absolute다. 즉시는 남는다.
    ClipEvent other;
    other.name = bench.assets.N("Slam");
    other.time = 1.0f;
    other.immediate = true;
    other.linkMethod = AnimationLinkMethod::Proportional;
    other.linkSlot = bench.assets.N("Face");
    REQUIRE(bench.PutOnClipboard(FixedId(WalkId), {&other}));
    bench.Commands().Paste({.track = {}, .time = 0.0});
    REQUIRE(bench.Refresh() && bench.PicksEvent("Slam", 0.0, 0));
    CHECK(bench.List()[0].linkMethod == AnimationLinkMethod::Absolute &&
          bench.List()[0].linkSlot.IsNone() && bench.List()[0].immediate);
    CHECK(bench.notices == 0);
}

TEST(EditorAnimation_EventCommandsPasteRefused) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.PasteText("{\"rocksAnimationEvents\":99,\"source\":\"\",\"events\":[]}"));
    CHECK(bench.notices == 1 &&
          ShowsAs(bench.lastNotice, "The events were copied with another version of the editor."));
    REQUIRE(bench.PasteText("{\"rocksAnimationEvents\":1,\"source\":\"x\",\"events\":[{}]}"));
    CHECK(bench.notices == 2 && ShowsAs(bench.lastNotice, "The copied events cannot be read."));

    // 트랙의 폭이 상한을 넘는다.
    ClipEvent low;
    low.name = bench.assets.N("Low");
    ClipEvent high;
    high.name = bench.assets.N("High");
    high.track = static_cast<int32>(AnimationEventDraft::MaxTracks);
    REQUIRE(bench.PutOnClipboard(FixedId(CompositionId), {&low, &high}));
    bench.Commands().Paste({.track = {}, .time = 0.0});
    CHECK(bench.notices == 3 &&
          ShowsAs(bench.lastNotice, "The asset cannot have that many event tracks."));
    CHECK(bench.Steps() == bench.steps && bench.List().Size() == 3 && bench.Tracks().Size() == 2);

    // 이벤트의 글이 아니면 붙일 것이 없다.
    REQUIRE(TestClipboard::Write("Hit"));
    CHECK(!bench.Commands().CanPaste() && !bench.commands->CanRun(GenericPasteCommand));
}

// 알림이 창을 닫아도 된다.
TEST(EditorAnimation_EventCommandsNoticeClosesTheWindow) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    bench.closesOnNotice = true;
    const SharedPtr<AnimationCompositionCommands> commands = bench.commands;
    REQUIRE(TestClipboard::Write("{\"rocksAnimationEvents\":99}"));
    commands->Run(GenericPasteCommand, false);
    CHECK(bench.notices == 1 && !bench.commands);
    // 놓은 뒤에는 모두 꺼진다.
    AnimationEventCommands& events = *commands->Events();
    CHECK(!events.CanRemove() && !events.CanCopy() && !events.CanCut() && !events.CanDuplicate());
    CHECK(!events.CanPaste() && !events.AddProblem().IsEmpty());
    events.Remove();
    events.Add("Late", {}, 0.0, false);
    events.InsertTrack({});
    CHECK(bench.Steps() == bench.steps);
}

// ---- 자르기와 복제 ----

TEST(EditorAnimation_EventCommandsCut) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Event(1)));
    REQUIRE(bench.Control(input::Key::X));
    CHECK(bench.List().Size() == 2 && bench.Steps() == bench.steps + 1);
    REQUIRE(bench.Undo() && bench.List().Size() == 3);
    // 복사하지 못하면 지우지 않는다.
    TestClipboard::Get().failsWrite = true;
    REQUIRE(bench.Select(bench.Event(1)) && bench.Control(input::Key::X));
    CHECK(bench.List().Size() == 3 && bench.notices == 1);
    CHECK(ShowsAs(bench.lastNotice, "The events could not be copied."));
}

// 클립보드의 글은 한 종류라 세그먼트와 이벤트를 함께 자르면 하나를 잃는다.
TEST(EditorAnimation_EventCommandsMixedSelection) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Event(0), bench.Segment(0, 0)));
    CHECK(!bench.commands->CanRun(GenericCutCommand) &&
          !bench.commands->CanRun(GenericCopyCommand) &&
          !bench.commands->CanRun(GenericDuplicateCommand));
    CHECK(bench.commands->CanRun(GenericDeleteCommand));
    REQUIRE(bench.Control(input::Key::X));
    CHECK(bench.Steps() == bench.steps);

    // 메뉴의 Delete Event는 이벤트만 지운다.
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Event(0))));
    CHECK(bench.HasRow("Cut") && !bench.IsOn("Cut") && !bench.IsOn("Copy") &&
          !bench.IsOn("Duplicate"));
    REQUIRE(bench.Invoke("Delete Event"));
    CHECK(bench.List().Size() == 2 && bench.assets.Order(0, "Walk,Run,Jog"));

    // 키는 모두 지운다.
    REQUIRE(bench.Undo() && bench.Select(bench.Event(0), bench.Segment(0, 0)) &&
            bench.Press(input::Key::Delete));
    CHECK(bench.List().Size() == 2 && bench.assets.Order(0, "Run,Jog"));
}

TEST(EditorAnimation_EventCommandsDuplicate) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Event(0)) && bench.Control(input::Key::D));
    // 시점 하나면 한 프레임 뒤다.
    CHECK(bench.PicksEvent("Hit", 1.5 + Frame, 0) && bench.Steps() == bench.steps + 1);
    REQUIRE(bench.Undo() && bench.Select(bench.Event(1)) && bench.Control(input::Key::D));
    CHECK(bench.PicksEvent("Swing", 2.0, 1));
    // 여럿이면 고른 것 전체의 길이만큼이다. Hit–Swing의 끝은 0.5초다.
    REQUIRE(bench.Undo() && bench.Select(bench.Event(0), bench.Event(1)) &&
            bench.Control(input::Key::D));
    REQUIRE(bench.List().Size() == 5 && bench.Lanes().SelectedCount() == 2);
    CHECK(bench.Lanes().IsSelected(bench.Event(2)) && Near(bench.List()[2].time, 2.0));
}

// ---- 더하기 ----

TEST(EditorAnimation_EventCommandsAdd) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    AnimationEventCommands& events = bench.Commands();
    CHECK(events.AddProblem().IsEmpty() && events.NameProblem("Boom").IsEmpty());
    CHECK(ShowsAs(events.NameProblem(""), "Enter a name for the event."));
    CHECK(events.NewTime(0.51, false) == 0.51 && events.NewTime(-1.0, true) == 0.0);
    CHECK(Near(events.NewTime(99.0, false), 2.5) && Near(events.NewTime(99.0, true), 2.5 - Frame));
    REQUIRE(bench.preferences.SetSnapsToFrames(true) && bench.Refresh());
    CHECK(Near(events.NewTime(0.51, false), 0.5));
    REQUIRE(bench.preferences.SetSnapsToFrames(false) && bench.Refresh());

    // 구간은 한 프레임이고 끝에 놓아도 길이 안이다.
    events.Add("Slide", Optional<uint32>(bench.TrackNumber(1)), 99.0, true);
    REQUIRE(bench.Refresh() && bench.PicksEvent("Slide", 2.5 - Frame, 1));
    CHECK(Near(bench.List()[3].duration, Frame) && bench.Steps() == bench.steps + 1);
    events.Add("", {}, 0.0, false);
    CHECK(bench.notices == 1 && bench.Steps() == bench.steps + 1);

    // 길이가 없으면 더할 수 없고 항목이 꺼진다.
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments.Clear();
        composition.slotTracks[1].segments.Clear();
        return true;
    }) && bench.Refresh());
    CHECK(ShowsAs(events.AddProblem(), "Add an animation to a slot before you add an event."));
    REQUIRE(bench.OpenMenu(bench.At(0.5, Combat, 0.5f)));
    CHECK(bench.HasRow(AddRow) && !bench.IsOn(AddRow) && !bench.IsOn(AddRangedRow));
}

TEST(EditorAnimation_EventCommandsAddFromTheMenu) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.At(0.5, Sounds, 0.5f)));
    // 이벤트 줄에는 섹션과 슬롯의 항목이 없다.
    CHECK(bench.IsOn(AddRangedRow) && !bench.HasRow("New Section\xE2\x80\xA6") &&
          !bench.HasRow("New Slot"));
    AnimationNamePicker* const picker = bench.OpenPicker(AddRow);
    REQUIRE(picker != nullptr);
    // 이 에셋의 이름이 순서대로 있다.
    REQUIRE(picker->RowCount() == 3);
    CHECK(picker->NameAt(0) == StringView("Hit") && picker->NameAt(1) == StringView("Step") &&
          picker->NameAt(2) == StringView("Swing"));
    picker->SetFilter("Boom");
    REQUIRE(picker->RowCount() == 1 && picker->IsCreateRow(0));
    picker->PickHighlighted();
    REQUIRE(bench.Refresh());
    CHECK(!bench.Menu().IsOpen() && bench.PicksEvent("Boom", 0.5, 1, 0.02));
    CHECK(bench.Steps() == bench.steps + 1);
}

// ---- 값 ----

TEST(EditorAnimation_EventCommandsEditOne) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    // 시점 이벤트에는 길이의 칸이 없다. Time, Frame, Minimum Trigger Weight다.
    REQUIRE(bench.SelectAnd(bench.Event(0)));
    CHECK(CommandsBench::Find<ui::SpinBox>(bench.Menu().MenuContent(), 3) == nullptr);
    REQUIRE(bench.TypeField(0, "1.25"));
    CHECK(!bench.Menu().IsOpen() && bench.PicksEvent("Hit", 1.25, 0));
    CHECK(bench.Steps() == bench.steps + 1);
    REQUIRE(bench.SelectAnd(bench.Event(0)) && bench.TypeField(1, "15"));
    CHECK(bench.PicksEvent("Hit", 0.5, 0));
    REQUIRE(bench.SelectAnd(bench.Event(0)) && bench.TypeField(2, "0.5"));
    CHECK(bench.List()[0].triggerWeightThreshold == 0.5f && bench.Steps() == bench.steps + 3);
    // 고치지 않은 값은 쓰지 않는다.
    REQUIRE(bench.SelectAnd(bench.Event(0)) && bench.TypeField(2, "0.5"));
    CHECK(bench.Steps() == bench.steps + 3);
    bench.Menu().Close();

    // 구간이면 Time, Frame, Duration, Duration in Frames, Minimum Trigger Weight다.
    REQUIRE(bench.SelectAnd(bench.Event(1)) && bench.TypeField(2, "0.5"));
    CHECK(Near(bench.List()[1].duration, 0.5));
    REQUIRE(bench.SelectAnd(bench.Event(1)) && bench.TypeField(3, "3"));
    CHECK(Near(bench.List()[1].duration, 0.1));
    // 끝까지만 늘어난다. 시작은 그대로다.
    REQUIRE(bench.SelectAnd(bench.Event(1)) && bench.TypeField(2, "99"));
    CHECK(Near(bench.List()[1].duration, 0.75) && Near(bench.List()[1].time, 1.75));
    // 시점 이벤트의 길이는 바꾸지 않는다.
    const usize steps = bench.Steps();
    bench.Commands().SetDuration(bench.Number(0), 0.5);
    bench.Commands().SetTime(9999u, 0.5);
    CHECK(bench.Steps() == steps);
}

TEST(EditorAnimation_EventCommandsEditMany) {
    EventCommandsBench bench;
    REQUIRE(bench.ready && bench.SelectAnd(bench.Event(1), bench.Event(2)));
    // 여럿이면 가중치만 있다.
    CHECK(CommandsBench::Find<ui::SpinBox>(bench.Menu().MenuContent(), 1) == nullptr);
    REQUIRE(bench.TypeField(0, "0.25"));
    CHECK(bench.List()[1].triggerWeightThreshold == 0.25f &&
          bench.List()[2].triggerWeightThreshold == 0.25f &&
          bench.List()[0].triggerWeightThreshold == ClipEventDefaultTriggerWeightThreshold);
    CHECK(bench.Steps() == bench.steps + 1);

    // 섞여 있으면 모두 켠다. 모두 켜져 있으면 끈다.
    REQUIRE(bench.SelectAnd(bench.Event(1), bench.Event(2)) && bench.Invoke("Make Immediate"));
    CHECK(bench.List()[1].immediate && bench.List()[2].immediate);
    REQUIRE(bench.SelectAnd(bench.Event(1), bench.Event(2)) && bench.Invoke("Make Immediate"));
    CHECK(!bench.List()[1].immediate && !bench.List()[2].immediate);
    CHECK(bench.Steps() == bench.steps + 3);

    // 이름만 바뀐다. 한 단계다.
    REQUIRE(bench.SelectAnd(bench.Event(1), bench.Event(2)));
    AnimationNamePicker* const picker = bench.OpenPicker(ReplaceRow);
    REQUIRE(picker != nullptr);
    picker->SetFilter("hit");
    REQUIRE(picker->RowCount() == 1 && !picker->IsCreateRow(0));
    picker->PickHighlighted();
    REQUIRE(bench.Refresh());
    CHECK(bench.List()[1].name == bench.assets.N("Hit") &&
          bench.List()[2].name == bench.assets.N("Hit"));
    CHECK(Near(bench.List()[1].duration, 0.25) && bench.List()[2].duration == 0.0f);
    CHECK(bench.Steps() == bench.steps + 4);
}

// ---- 트랙 ----

TEST(EditorAnimation_EventCommandsTracks) {
    EventCommandsBench bench;
    REQUIRE(bench.ready);
    AnimationEventCommands& events = bench.Commands();
    // 그 줄의 위에 넣고 이름의 칸을 연다.
    events.InsertTrack(Optional<uint32>(bench.TrackNumber(1)));
    REQUIRE(bench.Refresh() && bench.Tracks().Size() == 3);
    CHECK(bench.Tracks()[1] == bench.assets.N("1") && bench.List()[0].track == 0 &&
          bench.List()[1].track == 2);
    const AnimationTimelineRowCell* const cell = bench.view->Rows()->FindCell(Sounds);
    REQUIRE(cell != nullptr && cell->IsRenaming() && bench.Type("Feet"));
    CHECK(bench.Tracks()[1] == bench.assets.N("Feet"));
    events.InsertTrack({});
    REQUIRE(bench.Refresh());
    CHECK(bench.Tracks().Size() == 4 && bench.Tracks()[3] == bench.assets.N("1"));

    // 이벤트는 옆 트랙으로 간다. 마지막 하나는 남는다.
    while (bench.Tracks().Size() > 1) {
        const usize before = bench.Tracks().Size();
        events.RemoveTrack(bench.TrackNumber(0));
        REQUIRE(bench.Refresh() && bench.Tracks().Size() == before - 1);
    }

    CHECK(bench.List().Size() == 3 && bench.List()[1].track == 0);
    const usize steps = bench.Steps();
    events.RemoveTrack(bench.TrackNumber(0));
    events.RemoveTrack(9999u);
    CHECK(bench.Steps() == steps && bench.Tracks().Size() == 1);
}

} // namespace animation_event_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
