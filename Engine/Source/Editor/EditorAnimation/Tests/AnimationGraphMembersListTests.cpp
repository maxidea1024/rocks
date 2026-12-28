#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Members/AnimationGraphMembersSectionRow.h"
#include "AnimationGraphMembersTestBench.h"

#include <Base/InitializerList.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Members 탭의 목록 시험이다(Docs/Design/AnimationGraph 24.7절): 다시 채우기, 검색, 선택, 찾아가기,
// 메뉴, 읽기 전용, 창을 닫은 뒤.
namespace animation_graph_members_list_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Kind = AnimationGraphMemberKind;

namespace {

constexpr Kind Kinds[] = {Kind::Graph, Kind::Parameter, Kind::InputPose, Kind::Layer};

usize CountMenuRows(const ui::Element& element) noexcept {
    usize count = ui::ElementCast<ui::MenuRow>(&element) != nullptr ? 1 : 0;
    for (usize at = 0; at < element.ChildCount(); ++at) {
        count += CountMenuRows(*element.ChildAt(at));
    }

    return count;
}

AnimationGraphMembersSectionRow* SectionRow(MembersBench& bench, Kind kind) noexcept {
    ui::TreeView* const tree = bench.Members().Tree();
    for (usize at = 0; at < tree->ChildCount(); ++at) {
        auto* row = ui::ElementCast<AnimationGraphMembersSectionRow>(tree->ChildAt(at));
        if (row != nullptr && row->Key() == AnimationGraphMembersModel::SectionKey(kind)) {
            return row;
        }
    }

    return nullptr;
}

// row에 문맥 메뉴를 열고 항목의 수를 준다. 열지 못하면 0이다.
usize OpenMenuAt(MembersBench& bench, const ui::Element* row) noexcept {
    if (row == nullptr) {
        return 0;
    }

    const Vec2 at = row->GetGeometry().render.Apply(row->GetGeometry().size * 0.5f);
    if (!bench.screen.Click(at, input::MouseButton::Right) || !bench.Frame() ||
        !bench.Members().ContextMenu()->IsOpen()) {
        return 0;
    }

    const usize rows = CountMenuRows(*bench.Members().ContextMenu()->MenuContent());
    bench.Members().ContextMenu()->Close();
    return bench.Settle() ? rows : 0;
}

} // namespace

// 묶음 넷이 늘 있다. 노드를 넣고 되돌리면 목록이 따라간다.
TEST(EditorAnimation_GraphMembersFollowTheDocument) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    CHECK(bench.content.docks->IsOpen(AnimationGraphEditorMembersTab));
    const AnimationGraphMembersModel& model = bench.Model();
    for (const Kind kind : Kinds) {
        const uint64 section = AnimationGraphMembersModel::SectionKey(kind);
        CHECK(AnimationGraphMembersModel::SectionOf(section) == Optional<Kind>(kind));
        CHECK(bench.Members().Tree()->FindIndex(section));
        CHECK(SectionRow(bench, kind) != nullptr);
    }

    // 새 그래프에는 주 그래프만 있고, 그 이름은 에셋의 이름이다.
    REQUIRE(model.Members().Size() == 1);
    const uint64 main = model.Members()[0].key;
    CHECK(bench.NameOf(main) == "Moves" && !model.Members()[0].canRename);
    CHECK(model.KeyOfGraph(bench.Canvas().Graph()) == main);
    CHECK(!bench.registration.NeedsFrames());

    const uint64 machine = bench.AddMachine({-300, 0});
    REQUIRE(machine != NoAnimationGraphMemberKey);
    CHECK(model.Find(machine)->parent == main && model.Find(machine)->canRename);
    CHECK(model.ChildCount(main) == 1 && model.ChildKey(main, 0) == machine);
    CHECK(bench.Members().RowFor(machine) != nullptr);
    REQUIRE(bench.Undo());
    CHECK(model.Members().Size() == 1 && bench.Members().RowFor(machine) == nullptr);
    CHECK(model.Members()[0].key == main);
    REQUIRE(bench.Redo());
    CHECK(model.Members().Size() == 2);

    AssetOperationReport report(bench.screen.allocator);
    REQUIRE(bench.assets.assets.session.Rename(GraphPath, "Runs", report));
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(main) == "Runs");
}

// 문서를 고친 통지 안에서 읽지 않고 다음 프레임에 한 번 채운다. 끄는 동안과 이름을 고치는 동안에는
// 미룬다.
TEST(EditorAnimation_GraphMembersWaitForGestures) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != NoAnimationGraphMemberKey);

    GraphViewModel& graph = *bench.Canvas().Model();
    const Guid output = bench.FindNode(AnimationOutputNodeKey);
    nodegraph::NodeLayout place(bench.screen.allocator);
    place.node = output;
    place.position = {40, 40};
    nodegraph::GraphCommandList moves(bench.screen.allocator);
    REQUIRE(moves.SetLayout(bench.Canvas().Graph(), output, place));
    REQUIRE(graph.BeginInteraction(Text::FromValue("Move"), &bench).IsSuccess());
    REQUIRE(graph.UpdateInteraction(&bench, moves).IsSuccess());
    bench.Members().SetAssetName("Dragged");
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(bench.Model().Members()[0].key) == "Moves");
    CHECK(!bench.Members().NeedsUpdate());
    REQUIRE(graph.CommitInteraction(&bench).IsSuccess());
    CHECK(bench.Members().NeedsUpdate());
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(bench.Model().Members()[0].key) == "Dragged");

    REQUIRE(bench.SendKey(input::Key::F2));
    AnimationGraphMemberRow* const row = bench.Members().RowFor(speed);
    REQUIRE(row != nullptr && row->Label()->IsInEditMode());
    bench.Members().SetAssetName("Typed");
    REQUIRE(bench.Settle());
    CHECK(row->Label()->IsInEditMode());
    CHECK(bench.NameOf(bench.Model().Members()[0].key) == "Dragged");
    row->Label()->CancelEditMode();
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(bench.Model().Members()[0].key) == "Typed");
}

// 이름에 검색어가 든 줄과 그 조상만 보인다. 검색을 지우면 앞의 펼침으로 돌아간다.
TEST(EditorAnimation_GraphMembersSearch) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    const uint64 angle = bench.AddParameter("Angle");
    const uint64 machine = bench.AddMachine({-300, 0});
    REQUIRE(speed != 0 && angle != 0 && machine != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(machine);
    const uint64 main = bench.Model().Members()[0].key;
    const uint64 section = AnimationGraphMembersModel::SectionKey(Kind::Parameter);
    members.ToggleSection(section);
    REQUIRE(bench.Settle());
    CHECK(members.RowFor(speed) == nullptr);

    members.ApplyFilter(" SPE ");
    REQUIRE(bench.Settle());
    CHECK(bench.Model().IsShown(speed) && !bench.Model().IsShown(angle));
    CHECK(!bench.Model().IsShown(main) && !bench.Model().IsShown(machine));
    CHECK(members.RowFor(speed) != nullptr);
    // 묶음은 맞는 것이 없어도 남는다.
    CHECK(SectionRow(bench, Kind::Layer) != nullptr);

    // 조상은 이름이 맞지 않아도 보인다.
    members.ApplyFilter(bench.NameOf(machine));
    REQUIRE(bench.Settle());
    CHECK(bench.Model().IsShown(machine) && bench.Model().IsShown(main));
    CHECK(!bench.Model().IsShown(speed));

    members.ApplyFilter({});
    REQUIRE(bench.Settle());
    CHECK(bench.Model().IsShown(speed) && members.RowFor(speed) == nullptr);
    CHECK(!members.Tree()->IsExpanded(section) && members.Tree()->IsExpanded(main));

    // 새로 만든 줄이 검색어에 가려지면 검색어를 지운다.
    members.ToggleSection(section);
    REQUIRE(members.Search()->SetText("Angle"));
    members.ApplyFilter("Angle");
    const uint64 made = bench.AddParameter("Turn");
    REQUIRE(made != NoAnimationGraphMemberKey);
    CHECK(!bench.Model().IsFiltered() && members.Search()->GetText().IsEmpty());
    CHECK(members.RowFor(made) != nullptr);
}

// 멤버와 노드는 한쪽만 골라져 있다. 찾아가도 고른 멤버는 남는다.
TEST(EditorAnimation_GraphMembersShareTheSelection) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 base = bench.AddInputPose("Base");
    REQUIRE(base != NoAnimationGraphMemberKey);
    AnimationGraphMembersView& members = bench.Members();
    const Guid input = bench.FindNode(AnimationInputPoseNodeKey);
    CHECK(bench.Model().Find(base)->place.node == input);

    bench.Canvas().SetSelection(Span<const Guid>(&input, 1));
    CHECK(members.SelectedKey() == NoAnimationGraphMemberKey);
    members.SelectMember(base);
    CHECK(bench.Canvas().Selection().IsEmpty() && members.SelectedKey() == base);
    REQUIRE(bench.SendKey(input::Key::Enter));
    CHECK(bench.Canvas().IsSelected(input) && members.SelectedKey() == base);

    // 줄을 누르면 고르고 그래프의 선택을 비운다.
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    bench.Canvas().SetSelection(Span<const Guid>(&input, 1));
    const AnimationGraphMemberRow* const row = members.RowFor(speed);
    REQUIRE(row != nullptr);
    REQUIRE(bench.screen.Click(row->GetGeometry().render.Apply(row->GetGeometry().size * 0.5f)));
    CHECK(members.SelectedKey() == speed && bench.Canvas().Selection().IsEmpty());
}

// 그래프의 줄은 그 그래프를 연다. 파라미터는 이름 칸을 연다.
TEST(EditorAnimation_GraphMembersActivate) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid main = bench.Canvas().Graph();
    const uint64 machine = bench.AddMachine({-300, 0});
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(machine != 0 && speed != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.Activate(machine, 0);
    REQUIRE(bench.Settle());
    CHECK(bench.Canvas().Graph() == bench.Model().Find(machine)->graph);
    members.Activate(bench.Model().KeyOfGraph(main), 0);
    REQUIRE(bench.Settle());
    CHECK(bench.Canvas().Graph() == main);

    members.SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Enter));
    REQUIRE(members.RowFor(speed) != nullptr);
    CHECK(members.RowFor(speed)->Label()->IsInEditMode());
}

// 파라미터를 읽는 노드를 Find Results에 보인다. 없으면 알린다.
TEST(EditorAnimation_GraphMembersFindReferences) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    const ui::DockManager& docks = *bench.content.docks;
    bench.Members().FindReferences(speed);
    CHECK(bench.window.notices == 1 && !docks.IsOpen(AnimationGraphEditorFindResultsTab));
    CHECK(ShowsAs(bench.window.notice, "No node in this graph reads Speed"));

    REQUIRE(bench.Drop(speed, EmptySpot));
    bench.Members().FindReferences(speed);
    REQUIRE(bench.Settle());
    CHECK(bench.window.notices == 1 && docks.IsActive(AnimationGraphEditorFindResultsTab));
}

TEST(EditorAnimation_GraphMembersMenus) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(bench.Model().Members()[0].key);
    // 찾기, 이름, 잘라내기, 복사, 붙여넣기, 복제, 지우기다.
    CHECK(OpenMenuAt(bench, members.RowFor(speed)) == 7);
    CHECK(members.SelectedKey() == speed);
    // 파라미터, 입력 pose, 붙여넣기다.
    CHECK(OpenMenuAt(bench, SectionRow(bench, Kind::Layer)) == 3);

    AnimationGraphMembersSectionRow* const parameters = SectionRow(bench, Kind::Parameter);
    REQUIRE(parameters != nullptr);
    CHECK(parameters->AddButton()->GetVisibility() == ui::Visibility::Visible);
    CHECK(SectionRow(bench, Kind::Graph)->AddButton()->GetVisibility() ==
          ui::Visibility::Collapsed);
    REQUIRE(parameters->AddButton()->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    REQUIRE(bench.Settle());
    CHECK(bench.Count(Kind::Parameter) == 2);
}

// 읽기 전용이면 이동, 복사, 찾기만 된다.
TEST(EditorAnimation_GraphMembersReadOnly) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    AnimationGraphMembersView& members = bench.Members();
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    CHECK(members.NeedsUpdate());
    REQUIRE(bench.Settle());
    CHECK(SectionRow(bench, Kind::Parameter)->AddButton()->GetVisibility() ==
          ui::Visibility::Collapsed);
    REQUIRE(members.RowFor(speed) != nullptr);
    CHECK(members.RowFor(speed)->Label()->IsReadOnly());
    members.SelectMember(speed);
    for (const Guid id : {GenericRenameCommand, GenericDeleteCommand, GenericCutCommand,
                          GenericDuplicateCommand, GenericPasteCommand}) {
        CHECK(!members.Commands()->IsEnabled(id));
    }

    CHECK(members.Commands()->IsEnabled(GenericCopyCommand));
    const usize undos = bench.UndoCount();
    members.AddParameter(0);
    members.AddInputPose(0);
    members.CommitName(speed, "Pace");
    CHECK(!bench.Drop(speed, EmptySpot));
    REQUIRE(bench.Settle());
    CHECK(bench.UndoCount() == undos && bench.NameOf(speed) == "Speed");
    CHECK(bench.Model().Members().Size() == 2);

    document->SetReadOnly(false);
    REQUIRE(bench.Settle());
    CHECK(members.Commands()->IsEnabled(GenericDeleteCommand));
}

// 창을 닫으면 목록이 비고, 남은 요소의 조작은 아무 일도 하지 않는다. 떠 있던 물음의 답도 버린다.
TEST(EditorAnimation_GraphMembersAfterRelease) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot));
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Delete));
    REQUIRE(bench.questions == 1);
    const auto drag = bench.Drag(speed, bench.graphAsset);
    REQUIRE(drag);
    const ui::DragEvent event = bench.EventAt(drag, EmptySpot);
    const usize undos = bench.UndoCount();

    bench.content.release.Execute();
    CHECK(!members.NeedsUpdate() && !members.CanEdit() && bench.Model().Members().IsEmpty());
    bench.answer.ExecuteIfBound(ui::AppReturnType::Yes);
    members.AddParameter(0);
    members.AddInputPose(0);
    members.CommitName(speed, "Pace");
    members.SelectMember(speed);
    members.Activate(speed, 0);
    members.FindReferences(speed);
    members.ApplyFilter("Speed");
    members.Update();
    CHECK(!members.Commands()->IsEnabled(GenericPasteCommand));
    CHECK(members.JudgeMove(event, speed, false) == ui::DragOverReply::Unhandled);
    CHECK(!members.DropMove(event, speed, false));
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(bench.UndoCount() == undos && bench.window.notices == 0);
    CHECK(bench.Frame());
}

} // namespace animation_graph_members_list_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
