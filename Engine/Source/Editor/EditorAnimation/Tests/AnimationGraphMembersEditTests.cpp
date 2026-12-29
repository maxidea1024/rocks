#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMembersTestBench.h"

#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateMachineProperties.h>
#include <Base/InitializerList.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// Members 탭의 편집 시험이다(Docs/Design/AnimationGraph 24.7절): 만들기, 이름, 지우기, 클립보드.
// 편집은 저마다 실행 취소 하나이고, 되돌리면 문서와 파라미터가 처음과 같다.
namespace animation_graph_members_edit_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Kind = AnimationGraphMemberKind;

// 새 파라미터는 고른 파라미터의 뒤, 없으면 끝에 들어간다.
TEST(EditorAnimation_GraphMembersAddParameters) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    AnimationGraphMembersView& members = bench.Members();
    const usize undos = bench.UndoCount();
    members.AddParameter(0);
    const uint64 first = members.SelectedKey();
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("NewParameter") && bench.UndoCount() == undos + 1);
    REQUIRE(members.RowFor(first) != nullptr);
    CHECK(members.RowFor(first)->Label()->IsInEditMode());
    members.RowFor(first)->Label()->CancelEditMode();

    members.SelectMember(bench.Model().Members()[0].key);
    members.AddParameter(0);
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("NewParameter", "NewParameter_1"));
    members.RowFor(members.SelectedKey())->Label()->CancelEditMode();
    members.SelectMember(first);
    members.AddParameter(0);
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("NewParameter", "NewParameter_2", "NewParameter_1"));
    const AnimationGraphMember* const added = bench.Model().Find(members.SelectedKey());
    REQUIRE(added != nullptr);
    CHECK(added->index == 1 && added->type == AnimationValueType::Float);

    // 이름 칸이 열린 동안에는 목록을 바꾸지 않는다.
    members.RowFor(members.SelectedKey())->Label()->CancelEditMode();
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("NewParameter", "NewParameter_1"));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.HasParameters() && bench.Count(Kind::Parameter) == 0);
    REQUIRE(bench.Redo() && bench.Redo() && bench.Redo());
    CHECK(bench.HasParameters("NewParameter", "NewParameter_2", "NewParameter_1"));
}

// 이름을 바꾸면 그것을 읽는 노드도 함께 바뀐다. 같은 줄이 골라져 있고 되돌리기는 한 번이다.
TEST(EditorAnimation_GraphMembersRenameParameters) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    const uint64 angle = bench.AddParameter("Angle");
    REQUIRE(speed != 0 && angle != 0);
    REQUIRE(bench.Drop(speed, EmptySpot) && bench.Drop(speed, EmptySpot * 2.0f));
    CHECK(bench.ReaderCount("Speed") == 2);

    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(speed);
    const usize undos = bench.UndoCount();
    members.CommitName(speed, "  Pace ");
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("Pace", "Angle") && bench.UndoCount() == undos + 1);
    CHECK(bench.ReaderCount("Pace") == 2 && bench.ReaderCount("Speed") == 0);
    CHECK(members.SelectedKey() == speed && bench.NameOf(speed) == "Pace");
    CHECK(bench.questions == 0);

    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("Speed", "Angle") && bench.ReaderCount("Speed") == 2);
    REQUIRE(bench.Redo());
    CHECK(bench.HasParameters("Pace", "Angle") && bench.ReaderCount("Pace") == 2);

    // 같은 이름이면 편집이 없다. 앞뒤에 빈칸이 있는 이름도 고치지 않으면 그대로다.
    AnimationGraphMemberChange spaced = bench.InsertChange(0, "Turn ");
    REQUIRE(bench.Apply(spaced) && bench.Settle());
    const usize kept = bench.UndoCount();
    members.CommitName(bench.KeyOfParameter("Pace"), "Pace");
    members.CommitName(bench.KeyOfParameter("Turn "), "Turn ");
    REQUIRE(bench.Settle());
    CHECK(bench.UndoCount() == kept && bench.HasParameters("Turn ", "Pace", "Angle"));
    members.CommitName(bench.KeyOfParameter("Turn "), "Turn");
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("Turn", "Pace", "Angle"));
}

// 이름 칸이 받지 않는 이름이다. 확정해도 바뀌지 않고 까닭을 알린다.
TEST(EditorAnimation_GraphMembersRefuseNames) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    const uint64 base = bench.AddInputPose("Base");
    REQUIRE(speed != 0 && base != 0);
    AnimationGraphMembersView& members = bench.Members();
    Text error;
    CHECK(members.VerifyName(speed, "Speed", error) && members.VerifyName(speed, "SPEED", error));
    for (const StringView name : {StringView(""), StringView("None"), StringView("A/B")}) {
        CHECK(!members.VerifyName(speed, name, error) && !error.IsEmpty());
        CHECK(!members.VerifyName(base, name, error) && !error.IsEmpty());
    }

    // 파라미터와 입력 pose는 이름을 함께 쓴다.
    constexpr StringView Taken = "Another parameter or input pose already uses this name.";
    CHECK(!members.VerifyName(speed, "base", error) && ShowsAs(error, Taken));
    CHECK(!members.VerifyName(base, "speed", error) && ShowsAs(error, Taken));

    const usize undos = bench.UndoCount();
    members.CommitName(speed, "Base");
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(speed) == "Speed" && bench.UndoCount() == undos);
    CHECK(bench.window.notices == 1 && ShowsAs(bench.window.notice, "Speed was not renamed"));
    CHECK(ShowsAs(bench.window.detail, Taken));
}

// 이름 칸에 쓰고 Enter를 누르면 바뀐다.
TEST(EditorAnimation_GraphMembersNameField) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.SendKey(input::Key::F2));
    AnimationGraphMemberRow* const row = bench.Members().RowFor(speed);
    REQUIRE(row != nullptr && row->Label()->IsInEditMode());
    ui::EditableText& editor = row->Label()->Box()->Editor();
    REQUIRE(editor.SetText("Pace"));
    (void)editor.SendKey(0, input::InputEvent::KeyDown(input::Key::Enter),
                         {.key = input::Key::Enter});
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(speed) == "Pace" && bench.HasParameters("Pace"));
}

// 이름이 겹치는 파라미터는 저마다 줄이 있다. 하나를 바꿔도 읽는 노드는 그대로다. 어느 것을 읽는지
// 알 수 없다.
TEST(EditorAnimation_GraphMembersKeepReadersOfSharedNames) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 first = bench.AddParameter("Speed");
    REQUIRE(first != 0 && bench.Drop(first, EmptySpot));
    AnimationGraphMemberChange change = bench.InsertChange(1, "Speed");
    REQUIRE(bench.Apply(change) && bench.Settle());
    REQUIRE(bench.Count(Kind::Parameter) == 2);
    const uint64 second = bench.Model().KeyOfParameter(1);
    CHECK(bench.Model().KeyOfParameter(0) == first && second != first);

    bench.Members().SelectMember(second);
    bench.Members().CommitName(second, "Pace");
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("Speed", "Pace") && bench.ReaderCount("Speed") == 1);
    CHECK(bench.Members().SelectedKey() == second && bench.NameOf(second) == "Pace");

    // 겹칠 때 지우면 읽는 노드를 세지 않는다.
    REQUIRE(bench.Undo());
    bench.Members().SelectMember(bench.Model().KeyOfParameter(0));
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(bench.questions == 0 && bench.HasParameters("Speed"));
}

// 문서를 고치는 명령이 실패하면 먼저 넣은 파라미터도 남지 않는다.
TEST(EditorAnimation_GraphMembersEditsAreAtomic) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    REQUIRE(bench.AddParameter("Speed") != 0);
    const usize undos = bench.UndoCount();
    const usize nodes = bench.NodeCount();
    AnimationGraphMemberChange change = bench.InsertChange(1, "Angle");
    const Guid missing{1, 1};
    REQUIRE(change.commands.RemoveNodes(bench.Canvas().Graph(), Span<const Guid>(&missing, 1)));
    CHECK(!bench.Apply(change));
    CHECK(bench.HasParameters("Speed") && bench.NodeCount() == nodes);
    CHECK(bench.UndoCount() == undos);

    // 할 것이 없으면 실행 취소 단계가 생기지 않는다.
    AnimationGraphMemberChange nothing(bench.screen.allocator);
    CHECK(bench.Apply(nothing) && bench.UndoCount() == undos);
}

// 지우면 다음 줄, 없으면 앞 줄을 고른다. 복제와 붙여넣기는 겹치지 않는 이름을 만든다.
TEST(EditorAnimation_GraphMembersKeys) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 a = bench.AddParameter("A");
    const uint64 b = bench.AddParameter("B");
    const uint64 c = bench.AddParameter("C");
    REQUIRE(a != 0 && b != 0 && c != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(b);
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(bench.HasParameters("A", "C") && members.SelectedKey() == c);
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(members.SelectedKey() == a);

    REQUIRE(bench.SendKey(input::Key::D, true));
    CHECK(bench.HasParameters("A", "A_1"));
    CHECK(members.SelectedKey() == bench.KeyOfParameter("A_1"));
    REQUIRE(bench.SendKey(input::Key::X, true));
    CHECK(bench.HasParameters("A") && members.SelectedKey() == a);
    REQUIRE(bench.SendKey(input::Key::V, true) && bench.SendKey(input::Key::V, true));
    CHECK(bench.HasParameters("A", "A_1", "A_1_1"));
    CHECK(bench.questions == 0 && bench.window.notices == 0);

    // 붙여넣기 둘, 잘라내기, 복제, 지우기 둘을 차례로 되돌리고 다시 한다.
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("A", "A_1"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("A"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("A", "A_1"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("A"));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.HasParameters("A", "B", "C"));
    REQUIRE(bench.Redo() && bench.Redo());
    CHECK(bench.HasParameters("A"));
    REQUIRE(bench.Redo());
    CHECK(bench.HasParameters("A", "A_1"));
    REQUIRE(bench.Redo());
    CHECK(bench.HasParameters("A"));
    REQUIRE(bench.Redo() && bench.Redo());
    CHECK(bench.HasParameters("A", "A_1", "A_1_1"));
}

// 다른 그래프에 붙여도 타입, 기본값, 설명이 같다.
TEST(EditorAnimation_GraphMembersPasteIntoAnotherGraph) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    AnimationGraphMemberChange change = bench.InsertChange(0, "Steps");
    change.parameter.value.type = AnimationValueType::Int;
    change.parameter.value.defaultValue.intValue = 7;
    change.parameter.value.tooltip = Text::FromValue("Steps per cycle");
    REQUIRE(bench.Apply(change) && bench.Settle());
    bench.Members().SelectMember(bench.KeyOfParameter("Steps"));
    REQUIRE(bench.SendKey(input::Key::C, true));
    bench.CloseContent();

    REQUIRE(bench.OpenMembers("/Game/Other"));
    CHECK(bench.Members().Commands()->IsEnabled(GenericPasteCommand));
    REQUIRE(bench.SendKey(input::Key::V, true));
    REQUIRE(bench.HasParameters("Steps"));
    REQUIRE(bench.ReadGraph([](const AnimationGraph& graph) noexcept {
        const AnimationGraphParameter& pasted = graph.parameters[0];
        CHECK(pasted.type == AnimationValueType::Int && pasted.defaultValue.intValue == 7);
        CHECK(ShowsAs(pasted.tooltip, "Steps per cycle"));
    }));

    // 이름이 없는 파라미터는 복사하지 않고 알린다. 앞의 글은 남는다.
    AnimationGraphMemberChange unnamed(bench.screen.allocator);
    unnamed.parameter.kind = AnimationParameterChange::Kind::Insert;
    unnamed.parameter.index = 1;
    REQUIRE(bench.Apply(unnamed) && bench.Settle());
    bench.Members().SelectMember(bench.Model().KeyOfParameter(1));
    REQUIRE(bench.SendKey(input::Key::C, true));
    CHECK(bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "(Unnamed) could not be copied"));
    // 잘라내기도 지우지 않는다.
    REQUIRE(bench.SendKey(input::Key::X, true));
    CHECK(bench.Count(Kind::Parameter) == 2);
}

// 클립보드가 실패하면 알리고, 잘라내기는 지우지 않는다.
TEST(EditorAnimation_GraphMembersClipboardFailure) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    REQUIRE(bench.AddParameter("Speed") != 0);
    TestClipboard::Get().failsWrite = true;
    REQUIRE(bench.SendKey(input::Key::X, true));
    CHECK(bench.HasParameters("Speed") && bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "Speed could not be copied"));
    TestClipboard::Get().failsWrite = false;
}

// 입력 pose는 주 그래프에 생긴다. 다른 그래프를 보고 있으면 주 그래프로 간다.
TEST(EditorAnimation_GraphMembersInputPoses) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid main = bench.Canvas().Graph();
    const uint64 machine = bench.AddMachine({-300, 0});
    REQUIRE(machine != 0);
    bench.Members().Activate(machine, 0);
    REQUIRE(bench.Settle() && bench.Canvas().Graph() != main);
    const uint64 base = bench.AddInputPose("Base");
    REQUIRE(base != 0);
    CHECK(bench.Canvas().Graph() == main);
    const Guid node = bench.FindNode(AnimationInputPoseNodeKey);
    CHECK(node != Guid{} && bench.Model().Find(base)->place.node == node);

    // 캔버스에서 바꾼 이름도 따라온다. 줄은 그대로다.
    REQUIRE(bench.Undo());
    CHECK(bench.NameOf(base) == "Input");
    REQUIRE(bench.Redo());
    CHECK(bench.NameOf(base) == "Base");

    bench.Members().SelectMember(base);
    REQUIRE(bench.SendKey(input::Key::X, true));
    CHECK(bench.FindNode(AnimationInputPoseNodeKey) == Guid{} && bench.Count(Kind::InputPose) == 0);
    REQUIRE(bench.SendKey(input::Key::V, true));
    CHECK(bench.Count(Kind::InputPose) == 1);
}

// 그래프의 이름과 지우기는 주인 노드의 것이다. 주 그래프는 둘 다 할 수 없다.
TEST(EditorAnimation_GraphMembersGraphs) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 machine = bench.AddMachine({-300, 0});
    REQUIRE(machine != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(machine);
    members.CommitName(machine, "Movement");
    REQUIRE(bench.Settle());
    CHECK(bench.NameOf(machine) == "Movement" && members.SelectedKey() == machine);

    // 이름이 빈 주인은 이동 줄처럼 노드의 제목으로 보이고, 이름을 지을 수 있다.
    nodegraph::NodePropertyWriter writer(bench.screen.allocator,
                                         GeneratedType<AnimationStateMachineProperties>::Schema());
    auto unnamed = writer.Finish();
    nodegraph::GraphCommandList clears(bench.screen.allocator);
    REQUIRE(unnamed && clears.SetNodeProperties(bench.Canvas().Graph(),
                                                bench.FindNode(AnimationStateMachineNodeKey),
                                                unnamed.Value().View()));
    REQUIRE(bench.Execute(clears) && bench.Settle());
    CHECK(!bench.NameOf(machine).IsEmpty() && bench.Model().Find(machine)->canRename);
    REQUIRE(bench.Undo());
    CHECK(bench.NameOf(machine) == "Movement");
    const ui::CommandList& commands = *members.Commands();
    CHECK(commands.IsEnabled(GenericRenameCommand) && commands.IsEnabled(GenericDeleteCommand));
    CHECK(!commands.IsEnabled(GenericCopyCommand) && !commands.IsEnabled(GenericCutCommand) &&
          !commands.IsEnabled(GenericDuplicateCommand));

    const usize nodes = bench.NodeCount();
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(bench.NodeCount() == nodes - 1 && bench.Count(Kind::Graph) == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.NodeCount() == nodes && bench.Count(Kind::Graph) == 2);

    members.SelectMember(bench.Model().Members()[0].key);
    CHECK(!commands.IsEnabled(GenericRenameCommand) && !commands.IsEnabled(GenericDeleteCommand));
}

} // namespace animation_graph_members_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
