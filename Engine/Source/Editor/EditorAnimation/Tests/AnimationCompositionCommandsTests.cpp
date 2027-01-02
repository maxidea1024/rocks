#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionSegmentText.h"
#include "AnimationCompositionChildTestBench.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/SpinBox.h>

// 타임라인의 단축키, 오른쪽 메뉴, 이름 팝업, 두 번 누르기의 시험이다(Docs/Design/
// AnimationComposition 13.14.6절).
namespace animation_composition_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;

namespace {

double Width(const CommandsBench& bench) noexcept {
    const Interval<double>& range = bench.view->Scale().Range();
    return range.max - range.min;
}

} // namespace

TEST(EditorAnimation_CompositionCommandsStartRules) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.commands->Start(bench.StartArgs()).Error() == ErrorCode::AlreadyExists);
    auto other = SharedPtr<AnimationCompositionCommands>::TryMake(bench.screen.allocator,
                                                                  bench.screen.allocator);
    REQUIRE(other);
    CHECK(other.Value()->Start({}).Error() == ErrorCode::InvalidArgument);
    CHECK(!other.Value()->CanRun(AnimationCompositionZoomToFitCommand));

    // 셸의 명령 셋이 없어도 메뉴의 나머지는 있다.
    bench.commands->Release();
    auto args = bench.StartArgs();
    args.shell = nullptr;
    REQUIRE(bench.commands->Start(Move(args)));
    REQUIRE(bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
    CHECK(!bench.HasRow("Copy") && bench.IsOn("Delete Segment"));
}

TEST(EditorAnimation_CompositionCommandsReleaseTurnsAllOff) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
    ui::MenuRow* const row = bench.Row("Delete Segment");
    REQUIRE(row != nullptr);
    const SharedPtr<AnimationCompositionCommands> commands = bench.commands;
    bench.CloseParts();
    CHECK(!bench.Menu().IsOpen() && !commands->CanRun(GenericDeleteCommand));
    commands->Run(GenericDeleteCommand, false);
    CHECK(bench.assets.Order(0, "Walk,Run,Jog"));
    CHECK(!bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
}

// 지우기 키는 고른 것을 모두, 메뉴의 항목은 그 종류만 지운다.
TEST(EditorAnimation_CompositionCommandsDelete) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Select(bench.Section(1), bench.Segment(0, 2)));
    const usize steps = bench.Steps();
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Section(1))) && bench.Invoke("Delete Section"));
    CHECK(bench.Draft().Sections().Size() == 1 && bench.assets.Order(0, "Walk,Run,Jog"));
    CHECK(bench.Steps() == steps + 1);
    REQUIRE(bench.Undo() && bench.Select(bench.Section(1), bench.Segment(0, 2)));
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Segment(0, 2))) && bench.Invoke("Delete Segment"));
    CHECK(bench.Draft().Sections().Size() == 2 && bench.assets.Order(0, "Walk,Run"));

    REQUIRE(bench.Undo() && bench.Select(bench.Section(1), bench.Segment(0, 2)));
    REQUIRE(bench.Press(input::Key::Delete));
    CHECK(bench.Draft().Sections().Size() == 1 && bench.assets.Order(0, "Walk,Run"));
    CHECK(bench.Steps() == steps + 1);

    // 마지막 섹션은 남는다.
    REQUIRE(bench.Select(bench.Section(0)));
    CHECK(!bench.commands->CanRun(GenericDeleteCommand));
    REQUIRE(bench.Press(input::Key::Delete));
    CHECK(bench.Draft().Sections().Size() == 1 && bench.Steps() == steps + 1);
}

// Ctrl+D는 복제이고, 꺼졌거나 누른 채 되풀이돼도 트랙의 선택 해제가 되지 않는다.
TEST(EditorAnimation_CompositionCommandsKeysStayFromTheTrack) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Section(1)));
    CHECK(!bench.commands->CanRun(GenericDuplicateCommand));
    REQUIRE(bench.Control(input::Key::D));
    CHECK(bench.Picks(bench.Section(1)));

    REQUIRE(bench.Select(bench.Segment(0, 0)));
    REQUIRE(bench.screen.Key(input::Key::LeftControl) && bench.screen.Key(input::Key::D));
    CHECK(bench.assets.Order(0, "Walk,Walk,Run,Jog"));
    REQUIRE(bench.screen.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::D, true)));
    CHECK(bench.assets.Order(0, "Walk,Walk,Run,Jog") && bench.Lanes().SelectedCount() == 1);
    REQUIRE(bench.screen.Key(input::Key::D, false) &&
            bench.screen.Key(input::Key::LeftControl, false));
    REQUIRE(bench.Press(input::Key::Escape));
    CHECK(bench.Lanes().SelectedCount() == 0);
}

// 끄는 동안에는 명령이 돌지 않고 Esc만 트랙이 받는다.
TEST(EditorAnimation_CompositionCommandsWaitForTheDrag) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Focus());
    const usize steps = bench.Steps();
    REQUIRE(bench.screen.Down(bench.At(0.5, Base, 0.25f)) &&
            bench.screen.MoveTo(bench.At(1.0, Base, 0.25f)) &&
            bench.screen.MoveTo(bench.At(2.0, Base, 0.25f)));
    REQUIRE(bench.Lanes().IsDragging());
    REQUIRE(bench.screen.Key(input::Key::Delete) && bench.screen.Key(input::Key::Delete, false));
    CHECK(bench.Lanes().IsDragging() && bench.Steps() == steps);
    REQUIRE(bench.screen.Key(input::Key::Escape));
    CHECK(!bench.Lanes().IsDragging() && bench.assets.Order(0, "Walk,Run,Jog"));
    REQUIRE(bench.screen.Up(bench.At(2.0, Base, 0.25f)));
    CHECK(bench.Steps() == steps);
}

TEST(EditorAnimation_CompositionCommandsMenusByPlace) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    // 고르지 않은 항목 위면 그것이 먼저 골라진다.
    REQUIRE(bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
    CHECK(bench.Picks(bench.Segment(0, 0)));
    for (const StringView text : {"Cut", "Copy", "Duplicate", "Delete Segment", "Open Asset",
                                  "Browse to Asset", "Reset Segment Length", "Frames"}) {
        CHECK(bench.IsOn(text));
    }

    // 붙일 것이 없고, 선택기가 없는 셸이다.
    CHECK(bench.HasRow("Paste") && !bench.IsOn("Paste"));
    CHECK(bench.HasRow("Replace Animation\xE2\x80\xA6") &&
          !bench.IsOn("Replace Animation\xE2\x80\xA6"));
    CHECK(!bench.HasRow("New Slot") && !bench.HasRow("Delete Section"));
    REQUIRE(bench.Invoke("Open Asset"));
    CHECK(bench.opened == FixedId(WalkId) && bench.browsed.IsNull());
    REQUIRE(bench.OpenMenu(bench.At(1.5, Base, 0.75f)) && bench.Invoke("Browse to Asset"));
    CHECK(bench.browsed == FixedId(RunId));

    // 여럿이면 하나에만 하는 일이 없다.
    REQUIRE(bench.Select(bench.Segment(0, 0), bench.Segment(0, 1)));
    REQUIRE(bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
    CHECK(bench.Lanes().SelectedCount() == 2 && bench.IsOn("Copy"));
    CHECK(!bench.HasRow("Open Asset") && !bench.HasRow("Replace Animation\xE2\x80\xA6"));

    REQUIRE(bench.OpenMenu(bench.At(1.8, Upper, 0.5f)));
    for (const StringView text : {"Paste", "New Section\xE2\x80\xA6", "Slot Name", "New Slot",
                                  "Duplicate Slot", "Delete Slot", "Set as Root Motion Source",
                                  "Set Elements to", "Link All Elements to Slot"}) {
        CHECK(bench.HasRow(text));
    }

    REQUIRE(bench.OpenMenu(bench.Empty(0.5)));
    CHECK(bench.HasRow("New Section\xE2\x80\xA6") && bench.HasRow("New Slot"));
    CHECK(!bench.HasRow("Paste") && !bench.HasRow("Delete Slot"));
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Section(1))));
    CHECK(bench.IsOn("Delete Section") && bench.IsOn("Rename\xE2\x80\xA6"));
    CHECK(!bench.HasRow("Copy") && !bench.HasRow("New Slot"));
}

TEST(EditorAnimation_CompositionCommandsReadOnly) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Segment(0, 0)));
    // 읽기 전용 때문에 꺼지는지 보려면 먼저 모두 켜져 있어야 한다.
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [&](Skeleton& skeleton) noexcept {
                                              return skeleton.slotGroups[0].slots.TryPushBack(
                                                  bench.assets.N("FreeSlot"));
                                          }) &&
            bench.Refresh());
    bench.commands->Run(GenericCopyCommand, false);
    const Guid segmentCommands[] = {GenericCutCommand, GenericDuplicateCommand,
                                    GenericDeleteCommand, GenericPasteCommand};
    for (const Guid& command : segmentCommands) {
        CHECK(bench.commands->CanRun(command));
    }

    REQUIRE(bench.Select(bench.Section(1)));
    CHECK(bench.commands->CanRun(GenericRenameCommand));
    REQUIRE(bench.OpenMenu(bench.At(1.8, Upper, 0.5f)));
    CHECK(bench.IsOn("New Slot") && bench.IsOn("Duplicate Slot") && bench.IsOn("Delete Slot"));
    bench.Menu().Close();

    bench.assets.document->SetReadOnly(true);
    CHECK(!bench.commands->CanRun(GenericRenameCommand));
    REQUIRE(bench.Select(bench.Segment(0, 0)));
    CHECK(bench.commands->CanRun(GenericCopyCommand));
    for (const Guid& command : segmentCommands) {
        CHECK(!bench.commands->CanRun(command));
    }

    REQUIRE(bench.Refresh() && bench.OpenMenu(bench.At(1.8, Upper, 0.5f)));
    for (const StringView text : {"New Section\xE2\x80\xA6", "Slot Name", "New Slot",
                                  "Duplicate Slot", "Delete Slot", "Set Elements to"}) {
        CHECK(bench.HasRow(text) && !bench.IsOn(text));
    }

    bench.assets.document->SetReadOnly(false);
}

// ---- 이름 ----

TEST(EditorAnimation_CompositionCommandsAddSection) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    const usize steps = bench.Steps();
    REQUIRE(bench.OpenMenu(bench.At(0.5, Base, 0.75f)));
    REQUIRE(bench.Invoke("New Section\xE2\x80\xA6") && bench.Menu().IsOpen());
    // 팝업에 치는 글자는 단축키가 아니다.
    const double width = Width(bench);
    REQUIRE(bench.screen.Key(input::Key::F) && bench.screen.Key(input::Key::F, false));
    CHECK(Near(Width(bench), width));
    // 쓸 수 없는 이름이면 닫히지 않는다.
    REQUIRE(bench.Type("Loop"));
    CHECK(bench.Menu().IsOpen() && bench.Steps() == steps);
    REQUIRE(bench.Type("Intro"));
    CHECK(!bench.Menu().IsOpen() && bench.Steps() == steps + 1);
    const AnimationCompositionDraft& draft = bench.Draft();
    REQUIRE(draft.Sections().Size() == 3);
    CHECK(ShowsAs(bench.assets.edits.NameText(draft.Sections()[1].name), "Intro"));
    CHECK(Near(draft.Sections()[1].startTime, 0.5) && bench.Picks(bench.Section(1)));

    // 같은 시간에는 더할 수 없다.
    REQUIRE(bench.OpenMenu(bench.At(0.5, Base, 0.75f)));
    CHECK(bench.HasRow("New Section\xE2\x80\xA6") && !bench.IsOn("New Section\xE2\x80\xA6"));
}

TEST(EditorAnimation_CompositionCommandsRenameSection) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Section(1)));
    REQUIRE(bench.Press(input::Key::F2) && bench.Menu().IsOpen());
    REQUIRE(bench.Type("Cycle"));
    CHECK(!bench.Menu().IsOpen());
    CHECK(ShowsAs(bench.assets.edits.NameText(bench.Draft().Sections()[1].name), "Cycle"));
    CHECK(bench.Picks(bench.Section(1)));

    // Esc는 그대로 둔다. 자기 이름은 겹친 것이 아니다.
    const usize steps = bench.Steps();
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Section(1))));
    REQUIRE(bench.Invoke("Rename\xE2\x80\xA6") && bench.Menu().IsOpen());
    REQUIRE(bench.Press(input::Key::Escape));
    CHECK(!bench.Menu().IsOpen() && bench.Steps() == steps);
    REQUIRE(bench.Select(bench.Section(1)) && bench.Press(input::Key::F2) && bench.Type("Cycle"));
    CHECK(!bench.Menu().IsOpen() && bench.Steps() == steps);

    // 하나만 골랐을 때만 묻는다.
    REQUIRE(bench.Select(bench.Section(0), bench.Section(1)));
    CHECK(!bench.commands->CanRun(GenericRenameCommand));
}

// 이름을 묻는 동안 섹션이 없어지면 아무 일도 없다.
TEST(EditorAnimation_CompositionCommandsRenameLostSection) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Section(1)) && bench.Press(input::Key::F2));
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.sections[0].nextSection = {};
        return composition.sections.TryPopBack();
    }));
    const usize steps = bench.Steps();
    REQUIRE(bench.Type("Cycle"));
    CHECK(bench.Steps() == steps && bench.Draft().Sections().Size() == 1);
}

// ---- 시간 ----

TEST(EditorAnimation_CompositionCommandsSectionTimeFields) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    const usize steps = bench.Steps();
    const auto type = [&](usize field, StringView text) noexcept {
        if (!bench.OpenMenu(bench.PlaceOf(bench.Section(1)))) {
            return false;
        }

        auto* const box = CommandsBench::Find<ui::SpinBox>(bench.Menu().MenuContent(), field);
        if (box == nullptr) {
            return false;
        }

        const ui::Geometry& geometry = box->GetGeometry();
        return bench.screen.Click(geometry.render.Apply(geometry.size * 0.5f)) &&
               box->IsEditing() && bench.Type(text);
    };
    REQUIRE(type(0, "1.5"));
    CHECK(!bench.Menu().IsOpen() && Near(bench.Draft().Sections()[1].startTime, 1.5));
    CHECK(bench.Steps() == steps + 1);
    REQUIRE(type(1, "15"));
    CHECK(Near(bench.Draft().Sections()[1].startTime, 0.5) && bench.Steps() == steps + 2);
    // 끝의 한 프레임 앞까지다.
    REQUIRE(type(0, "99"));
    CHECK(Near(bench.Draft().Sections()[1].startTime, 2.5 - 1.0 / 30.0));
    CHECK(bench.Steps() == steps + 3);

    // 고치지 않은 값은 쓰지 않는다.
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Section(1))));
    bench.Menu().Close();
    CHECK(bench.Refresh() && bench.Steps() == steps + 3);
    // 첫 섹션은 늘 0초다.
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Section(0))));
    CHECK(CommandsBench::Find<ui::SpinBox>(bench.Menu().MenuContent()) == nullptr);
}

TEST(EditorAnimation_CompositionSectionNewTimes) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionSectionCommands& sections = bench.commands->Sections();
    CHECK(sections.NewTime(0.51) == 0.51 && sections.NewTime(-3.0) == 0.0);
    // 프레임에 붙이는 설정이면 가까운 프레임이다.
    REQUIRE(bench.preferences.SetSnapsToFrames(true) && bench.Refresh());
    CHECK(Near(sections.NewTime(0.51), 0.5));
    REQUIRE(bench.preferences.SetSnapsToFrames(false) && bench.Refresh());
    CHECK(Near(sections.NewTime(99.0), 2.5 - 1.0 / 30.0) && sections.AddProblem(99.0).IsEmpty());
    CHECK(ShowsAs(sections.AddProblem(1.0), "A section already starts at this time."));
    CHECK(ShowsAs(sections.NameProblem("", {}), "Enter a name for the section."));
    CHECK(ShowsAs(sections.NameProblem("Loop", {}), "A section already has this name."));
    const Optional<uint32> loop(bench.assets.edits.SectionNumber(1));
    CHECK(sections.NameProblem("Loop", loop).IsEmpty());
    CHECK(!sections.NameProblem("Default", loop).IsEmpty());

    // 모두 골라 지우면 첫 섹션이 남는다.
    REQUIRE(bench.Select(bench.Section(0), bench.Section(1)));
    sections.Remove();
    REQUIRE(bench.Draft().Sections().Size() == 1);
    CHECK(ShowsAs(bench.assets.edits.NameText(bench.Draft().Sections()[0].name), "Default"));
    CHECK(!sections.CanRemove());

    // 비어 있으면 놓을 시간이 없다.
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        for (AnimationCompositionSlotTrack& track : composition.slotTracks) {
            track.segments.Clear();
        }

        return true;
    }));
    CHECK(
        ShowsAs(sections.AddProblem(0.5), "Add an animation to a slot before you add a section."));
    sections.Add("Intro", 0.5);
    CHECK(bench.notices == 1 && bench.Draft().Sections().Size() == 1);
}

// ---- 화면 ----

TEST(EditorAnimation_CompositionCommandsZoomToFit) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Segment(0, 1)));
    REQUIRE(bench.Press(input::Key::F));
    Interval<double> range = bench.view->Scale().Range();
    CHECK(Near(range.min, 0.95) && Near(range.max, 2.05));

    // 섹션 하나는 길이가 없다. 보이게만 한다.
    REQUIRE(bench.Select(bench.Section(0)));
    REQUIRE(bench.Press(input::Key::F));
    CHECK(Near(Width(bench), 1.1) && bench.view->Scale().Range().Contains(0.0));

    REQUIRE(bench.Press(input::Key::Escape) && bench.Lanes().SelectedCount() == 0);
    REQUIRE(bench.Press(input::Key::F));
    range = bench.view->Scale().Range();
    CHECK(Near(range.min, -0.125) && Near(range.max, 2.625));

    // 길이가 없는 범위는 그대로 둔다.
    bench.view->ZoomTo({1.0, 1.0});
    CHECK(Near(Width(bench), 2.75));
}

TEST(EditorAnimation_CompositionCommandsDoubleClickOpens) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    const auto twice = [&](Vec2 at) noexcept {
        return bench.screen.Click(at) &&
               bench.screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
               bench.screen.Up(at);
    };
    REQUIRE(twice(bench.At(1.8, Upper, 0.5f)));
    CHECK(bench.opened.IsNull());
    // 클립을 열다가 창이 닫혀도 된다.
    bench.closesOnOpen = true;
    REQUIRE(twice(bench.At(1.5, Base, 0.75f)));
    CHECK(bench.opened == FixedId(RunId) && !bench.commands);
}

// 파생 컴포지션에서는 구성의 명령이 꺼지고 부모의 묶음이 있다.
TEST(EditorAnimation_CompositionCommandsOfAChild) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.OpenMenu(bench.Empty(0.5)));
    CHECK(!bench.HasRow("Find Parent") && !bench.HasRow("Detach From Parent"));
    REQUIRE(MakeChild(bench.assets) && AddSubstitution(bench.assets, RunId, SprintId) &&
            bench.Refresh());

    REQUIRE(bench.Select(bench.Segment(0, 1)));
    REQUIRE(bench.OpenMenu(bench.At(1.5, Base, 0.75f)));
    CHECK(bench.HasRow("Delete Segment") && !bench.IsOn("Delete Segment"));
    CHECK(!bench.IsOn("Duplicate") && !bench.IsOn("Reset Segment Length") && bench.IsOn("Copy"));
    REQUIRE(bench.Invoke("Revert To Parent"));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog") && bench.Steps() == 1);
    REQUIRE(bench.Undo() && bench.assets.Order(0, "Walk,Sprint,Jog"));
    REQUIRE(bench.Select(bench.Segment(0, 0)) && bench.OpenMenu(bench.At(0.5, Base, 0.25f)));
    CHECK(bench.HasRow("Revert To Parent") && !bench.IsOn("Revert To Parent"));

    REQUIRE(bench.Invoke("Find Parent") && bench.browsedParent == FixedId(BaseId));
    REQUIRE(bench.OpenMenu(bench.Empty(0.5)) && !bench.IsOn("New Section\xE2\x80\xA6"));
    REQUIRE(bench.Invoke("Edit Parent") && bench.openedParent == FixedId(BaseId));
    REQUIRE(bench.OpenMenu(bench.Empty(0.5)) && bench.Invoke("Detach From Parent"));
    CHECK(!bench.assets.edits.IsChild() && bench.assets.Order(0, "Walk,Sprint,Jog"));
    REQUIRE(bench.OpenMenu(bench.Empty(0.5)));
    CHECK(!bench.HasRow("Find Parent") && bench.IsOn("New Section\xE2\x80\xA6"));
}

// 바꿀 때 가산 종류를 보고, 부모의 클립을 고르면 되돌린다.
TEST(EditorAnimation_CompositionCommandsReplaceInAChild) {
    CommandsBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets) && bench.Refresh());
    AnimationCompositionSegmentCommands& segments = bench.commands->Segments();
    const uint32 walk = NumberOfTrackItem(bench.Segment(0, 0));
    CHECK(segments.CouldReplace(walk, FixedId(SprintId)));
    CHECK(segments.CouldReplace(walk, FixedId(WalkId)));
    CHECK(!segments.CouldReplace(walk, FixedId(LeanId)));
    CHECK(!segments.CouldReplace(walk, FixedId(GallopId)));
    segments.ReplaceClip(walk, FixedId(SprintId));
    CHECK(bench.Refresh() && bench.assets.Order(0, "Sprint,Run,Jog"));
    CHECK(segments.CanRevert(walk) && bench.notices == 0);
    segments.ReplaceClip(walk, FixedId(LeanId));
    segments.ReplaceClip(walk, FixedId(GallopId));
    CHECK(bench.notices == 2 && bench.assets.Order(0, "Sprint,Run,Jog"));
    segments.ReplaceClip(walk, FixedId(WalkId));
    CHECK(bench.Refresh() && bench.assets.Order(0, "Walk,Run,Jog") && !segments.CanRevert(walk));
    CHECK(SubstitutionCount(bench.assets) == 0 && bench.assets.failures == 0);
}

} // namespace animation_composition_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
