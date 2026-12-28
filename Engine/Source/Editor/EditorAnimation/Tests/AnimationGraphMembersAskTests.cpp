#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Members/AnimationGraphCallers.h"
#include "AnimationGraphMembersTestBench.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <Base/InitializerList.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>

// Members 탭의 물음과 끌어 놓기 시험이다(Docs/Design/AnimationGraph 24.7절).
namespace animation_graph_members_ask_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Kind = AnimationGraphMemberKind;

namespace {

constexpr StringView CalledPath = "/Game/Called";

// called를 부르는 그래프를 만든다. 창은 닫고 패키지는 열어 둔다. saves면 저장한다.
bool MakeCaller(MembersBench& bench, AssetId called, bool saves) noexcept {
    if (!bench.OpenMembers() || !bench.AddFromMenu("Call Graph", {-300, 0})) {
        return false;
    }

    nodegraph::NodePropertyWriter writer(bench.screen.allocator,
                                         GeneratedType<AnimationCallGraphProperties>::Schema());
    if (!writer.WriteText("name", "Upper") || !writer.WriteGuid("graph", called.value)) {
        return false;
    }

    auto bytes = writer.Finish();
    nodegraph::GraphCommandList list(bench.screen.allocator);
    const bool made =
        bytes &&
        list.SetNodeProperties(bench.Canvas().Graph(), bench.FindNode(AnimationCallGraphNodeKey),
                               bytes.Value().View()) &&
        bench.Execute(list) && (!saves || bench.Save()) && bench.Frame();
    bench.CloseContent();
    return made;
}

// 파라미터 Speed와 Angle이 있는 그래프를 저장하고, 그것을 부르는 그래프를 만든 뒤 다시 연다.
bool OpenCalled(MembersBench& bench, bool savesCaller) noexcept {
    if (!bench.OpenMembers(CalledPath) || bench.AddParameter("Speed") == 0 ||
        bench.AddParameter("Angle") == 0 || !bench.Save() || !bench.Frame()) {
        return false;
    }

    const AssetId called = bench.graphAsset;
    bench.CloseContent();
    if (!MakeCaller(bench, called, savesCaller)) {
        return false;
    }

    bench.graphAsset = called;
    return bench.Open() && bench.Attach();
}

} // namespace

// 읽는 노드가 있으면 묻고 지운다. 노드는 남는다.
TEST(EditorAnimation_GraphMembersAskBeforeLosingReaders) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot));
    const usize nodes = bench.NodeCount();
    bench.Members().SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Delete));
    REQUIRE(bench.questions == 1);
    CHECK(ShowsAs(bench.question, "1 node in this graph reads Speed. Without it, the graph has "
                                  "errors.\n\nDelete Speed?"));
    // 물음이 떠 있는 동안에는 다시 묻지 않는다.
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(bench.questions == 1 && bench.HasParameters("Speed"));
    REQUIRE(bench.Reply(ui::AppReturnType::No));
    CHECK(bench.HasParameters("Speed"));

    REQUIRE(bench.SendKey(input::Key::Delete) && bench.Reply(ui::AppReturnType::Yes));
    CHECK(bench.questions == 2 && bench.HasParameters() && bench.NodeCount() == nodes);
    CHECK(bench.ReaderCount("Speed") == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("Speed"));
}

// 부르는 그래프가 있으면 이름을 바꾸거나 지우기 전에 묻는다. 저장하지 않은 그래프도 센다.
TEST(EditorAnimation_GraphMembersAskAboutCallers) {
    for (const bool saves : {true, false}) {
        MembersBench bench;
        REQUIRE(OpenCalled(bench, saves));
        const auto callers = CountAnimationGraphCallers(bench.assets.Packages(), bench.graphAsset,
                                                        bench.screen.allocator);
        CHECK(callers && *callers == 1);
        AnimationGraphMembersView& members = bench.Members();
        const uint64 speed = bench.KeyOfParameter("Speed");
        REQUIRE(speed != 0);
        members.CommitName(speed, "Pace");
        REQUIRE(bench.Settle() && bench.questions == 1);
        CHECK(bench.NameOf(speed) == "Speed");
        CHECK(ShowsAs(bench.question,
                      "1 other animation graph uses this graph. Connections and values that they "
                      "set for Speed will be lost.\n\nRename Speed to Pace?"));
        REQUIRE(bench.Reply(ui::AppReturnType::Yes));
        CHECK(bench.HasParameters("Pace", "Angle"));

        // 대소문자만 바꾸면 핀이 그대로라 묻지 않는다.
        members.CommitName(speed, "PACE");
        REQUIRE(bench.Settle());
        CHECK(bench.questions == 1 && bench.NameOf(speed) == "PACE");

        members.SelectMember(speed);
        REQUIRE(bench.SendKey(input::Key::Delete) && bench.questions == 2);
        REQUIRE(bench.Reply(ui::AppReturnType::No));
        CHECK(bench.HasParameters("PACE", "Angle"));
    }
}

// 이 창에서 만들고 아직 저장하지 않은 파라미터는 부르는 그래프가 볼 수 없다. 저장한 뒤에는 묻는다.
TEST(EditorAnimation_GraphMembersDoNotAskAboutNewOnes) {
    MembersBench bench;
    REQUIRE(OpenCalled(bench, true));
    const uint64 turn = bench.AddParameter("Turn");
    REQUIRE(turn != 0);
    CHECK(bench.questions == 0);
    bench.Members().CommitName(turn, "Lean");
    REQUIRE(bench.Settle());
    CHECK(bench.questions == 0 && bench.NameOf(turn) == "Lean");
    REQUIRE(bench.Save() && bench.Settle());
    bench.Members().CommitName(turn, "Tilt");
    REQUIRE(bench.Settle());
    CHECK(bench.questions == 1 && bench.NameOf(turn) == "Lean");
}

// 묻는 동안 문서가 바뀌면 답한 뒤 다시 찾고 다시 검사한다.
TEST(EditorAnimation_GraphMembersCheckAgainAfterAsking) {
    MembersBench bench;
    REQUIRE(OpenCalled(bench, true));
    const uint64 speed = bench.KeyOfParameter("Speed");
    REQUIRE(speed != 0);
    bench.Members().CommitName(speed, "Pace");
    REQUIRE(bench.Settle() && bench.questions == 1);
    AnimationGraphMemberChange taken = bench.InsertChange(2, "Pace");
    REQUIRE(bench.Apply(taken));
    // 결과가 빈 그래프라 저장할 때도 알림이 떴다.
    const int32 notices = bench.window.notices;
    REQUIRE(bench.Reply(ui::AppReturnType::Yes));
    CHECK(bench.HasParameters("Speed", "Angle", "Pace"));
    CHECK(bench.window.notices == notices + 1);
    CHECK(ShowsAs(bench.window.notice, "Speed was not renamed"));

    // 사라진 멤버면 할 일이 없다.
    bench.Members().SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Delete) && bench.questions == 2);
    AnimationGraphMemberChange removed(bench.screen.allocator);
    removed.parameter.kind = AnimationParameterChange::Kind::Remove;
    REQUIRE(bench.Apply(removed));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Reply(ui::AppReturnType::Yes));
    CHECK(bench.HasParameters("Angle", "Pace") && bench.UndoCount() == undos);
}

// 물음은 편집기의 창 위에 대화상자로 뜬다. 창을 놓으면 답 없이 닫힌다.
TEST(EditorAnimation_GraphMembersQuestionWindow) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    AnimationGraphMembersView& members = bench.Members();
    members.SetQuestionHook({});
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot));
    members.SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Delete) && bench.modals->isOpen);
    auto* dialog = ui::ElementCast<ui::MessageDialog>(bench.modals->content.Get());
    // Yes, No 순서다.
    REQUIRE(dialog != nullptr && dialog->ButtonCount() == 2);
    REQUIRE(dialog->PressButton(1) && bench.Settle());
    CHECK(!bench.modals->isOpen && bench.HasParameters("Speed"));

    REQUIRE(bench.SendKey(input::Key::Delete) && bench.modals->isOpen);
    dialog = ui::ElementCast<ui::MessageDialog>(bench.modals->content.Get());
    REQUIRE(dialog != nullptr && dialog->PressButton(0) && bench.Settle());
    CHECK(!bench.modals->isOpen && bench.HasParameters());

    REQUIRE(bench.Undo());
    const usize undos = bench.UndoCount();
    members.SelectMember(bench.KeyOfParameter("Speed"));
    REQUIRE(bench.SendKey(input::Key::Delete) && bench.modals->isOpen);
    bench.content.release.Execute();
    CHECK(!bench.modals->isOpen && bench.UndoCount() == undos);
}

// 그래프의 세션이 닫히면 목록이 비고, 밀린 물음과 떠 있는 물음을 버린다.
TEST(EditorAnimation_GraphMembersSessionCloses) {
    for (const bool isShown : {false, true}) {
        MembersBench bench;
        REQUIRE(bench.OpenMembers());
        AnimationGraphMembersView& members = bench.Members();
        members.SetQuestionHook({});
        const uint64 speed = bench.AddParameter("Speed");
        REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot));
        members.SelectMember(speed);
        (void)members.SendKey(0, input::InputEvent::KeyDown(input::Key::Delete),
                              {.key = input::Key::Delete});
        REQUIRE(!isShown || bench.Settle());
        CHECK(bench.modals->isOpen == isShown);
        REQUIRE(bench.graphs.CloseSessions(bench.registration.Nodes().Documents().Registry()));
        CHECK(!bench.modals->isOpen && bench.Model().Members().IsEmpty() && !members.CanEdit());
        members.Update();
        CHECK(!bench.modals->isOpen && bench.HasParameters("Speed"));
    }
}

// 검색 칸에 초점이 있으면 멤버의 키를 받지 않는다.
TEST(EditorAnimation_GraphMembersKeepKeysInSearch) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    AnimationGraphMembersView& members = bench.Members();
    members.SelectMember(speed);
    const usize undos = bench.UndoCount();
    REQUIRE(bench.screen.app.SetFocus(0, *members.Search()));
    REQUIRE(bench.screen.app.IsFocusWithin(*members.Search()));
    CHECK(!bench.SendKey(input::Key::Delete));
    REQUIRE(bench.Settle());
    CHECK(bench.HasParameters("Speed") && bench.UndoCount() == undos);
}

// 파라미터의 줄을 다른 줄의 위나 아래에 놓아 순서를 바꾼다.
TEST(EditorAnimation_GraphMembersReorder) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 a = bench.AddParameter("A");
    const uint64 b = bench.AddParameter("B");
    const uint64 c = bench.AddParameter("C");
    REQUIRE(a != 0 && b != 0 && c != 0);
    AnimationGraphMembersView& members = bench.Members();
    const auto drag = bench.Drag(a, bench.graphAsset);
    const auto other = bench.Drag(a, FixedId(WalkId));
    REQUIRE(drag && other);
    // 줄의 위쪽이나 아래쪽을 가리키는 사건이다.
    const auto at = [&](uint64 key, bool below,
                        const SharedPtr<AnimationGraphMemberDragOperation>& dragged) noexcept {
        const ui::Geometry& row = members.RowFor(key)->GetGeometry();
        const Vec2 local{row.size.x * 0.5f, row.size.y * (below ? 0.75f : 0.25f)};
        return ui::DragEvent{.pointer = {ui::PointerEventType::Move, row.render.Apply(local)},
                             .modifiers = {},
                             .operation = dragged};
    };
    // 자리가 그대로인 곳은 받지 않는다.
    CHECK(members.RowFor(a)->OnDragOver(at(a, true, drag)) == ui::DragOverReply::Unhandled);
    CHECK(members.RowFor(b)->OnDragOver(at(b, false, drag)) == ui::DragOverReply::Unhandled);
    CHECK(!members.RowFor(b)->DropLine());
    CHECK(members.RowFor(c)->OnDragOver(at(c, true, other)) == ui::DragOverReply::Unhandled);
    CHECK(members.RowFor(c)->OnDragOver(at(c, true, drag)) == ui::DragOverReply::Accept);
    REQUIRE(members.RowFor(c)->DropLine());
    CHECK(*members.RowFor(c)->DropLine());
    members.RowFor(c)->OnDragLeave(at(c, true, drag));
    CHECK(!members.RowFor(c)->DropLine());

    const usize undos = bench.UndoCount();
    REQUIRE(members.RowFor(c)->OnDrop(at(c, true, drag)) && bench.Settle());
    CHECK(bench.HasParameters("B", "C", "A") && bench.UndoCount() == undos + 1);
    CHECK(members.SelectedKey() == a && bench.Model().KeyOfParameter(2) == a);
    REQUIRE(members.RowFor(b)->OnDrop(at(b, false, drag)) && bench.Settle());
    CHECK(bench.HasParameters("A", "B", "C"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("B", "C", "A"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasParameters("A", "B", "C"));
    REQUIRE(bench.Redo());
    CHECK(bench.HasParameters("B", "C", "A"));
}

// 그래프에 놓으면 그 타입의 노드가 생긴다. 핀 위면 잇는다.
TEST(EditorAnimation_GraphMembersDropOnTheGraph) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0);
    const usize nodes = bench.NodeCount();
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Drop(speed, EmptySpot));
    CHECK(bench.NodeCount() == nodes + 1 && bench.UndoCount() == undos + 1);
    CHECK(bench.ReaderCount("Speed") == 1);
    CHECK(bench.Canvas().IsSelected(bench.FindNode("Animation.Parameter.Float")));
    CHECK(bench.Members().SelectedKey() == NoAnimationGraphMemberKey);

    // Alpha는 Float 핀이고 Source는 파라미터를 이을 수 없는 핀이다.
    REQUIRE(bench.AddFromMenu("Modify Curves", {-300, 0}));
    const Guid curves = bench.FindNode(AnimationModifyCurvesNodeKey);
    REQUIRE(bench.Canvas().JumpToNode(curves) && bench.Settle());
    const auto spotOf = [&](StringView pin) noexcept {
        auto name = bench.assets.env.names.TryIntern(pin);
        const Optional<Vec2> end =
            name
                ? bench.Canvas().PinEndpoint({curves, name.Value(), nodegraph::PinDirection::Input})
                : Optional<Vec2>();
        CHECK(end);
        return end ? bench.Canvas().View().PanelToGraph(*end) : EmptySpot;
    };
    REQUIRE(bench.Drop(speed, spotOf("Alpha")));
    CHECK(bench.NodeCount() == nodes + 3 && bench.EdgeCount() == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.NodeCount() == nodes + 2 && bench.EdgeCount() == 0);
    // 이을 수 없는 핀이면 노드만 둔다.
    REQUIRE(bench.Drop(speed, spotOf("Source")));
    CHECK(bench.NodeCount() == nodes + 3 && bench.EdgeCount() == 0);
}

// 받지 않는 곳은 까닭을 보인다.
TEST(EditorAnimation_GraphMembersRefuseDrops) {
    MembersBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    const uint64 machine = bench.AddMachine({-300, 0});
    REQUIRE(speed != 0 && machine != 0);
    const auto foreign = bench.Drag(speed, FixedId(WalkId));
    const auto drag = bench.Drag(speed, bench.graphAsset);
    REQUIRE(foreign && drag);
    ui::DragEvent event = bench.EventAt(foreign, EmptySpot);
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(ShowsAs(foreign->ShownText(), "Parameters cannot be placed in another animation graph"));
    CHECK(!bench.Canvas().OnDrop(event));

    // 상태 기계의 그래프에는 값 노드를 둘 수 없다.
    bench.Members().Activate(machine, 0);
    REQUIRE(bench.Settle());
    event = bench.EventAt(drag, EmptySpot);
    const usize undos = bench.UndoCount();
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(ShowsAs(drag->ShownText(), "This graph cannot have parameter nodes"));
    CHECK(!bench.Canvas().OnDrop(event) && bench.UndoCount() == undos);

    // 끄는 사이 사라진 파라미터다.
    bench.Members().SelectMember(speed);
    REQUIRE(bench.SendKey(input::Key::Delete));
    CHECK(bench.Canvas().OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(ShowsAs(drag->ShownText(), "The parameter no longer exists"));
    CHECK(!bench.Canvas().OnDrop(event));
}

} // namespace animation_graph_members_ask_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
