#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Slots/AnimationSlotManagerPanel.h"
#include "../Private/Slots/AnimationSlotTree.h"
#include "../Private/Slots/AnimationSlotTreeItem.h"
#include "AnimationGraphDetailsTestBench.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Core/Text/NamePool.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphDetails.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/RuntimeTypeOps.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/TreeView.h>

// 창의 Details 탭을 진짜 속성 화면으로 시험한다(Docs/Design/AnimationGraph 24.8.3절).
namespace animation_graph_details_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_details_test_support;
using Kind = AnimationGraphMemberKind;

namespace {

constexpr StringView FloatParameterKey = "Animation.Parameter.Float";
constexpr StringView BoolParameterKey = "Animation.Parameter.Bool";
constexpr uint64 HorseClipId = ExtraId;
// 없는 그래프다.
constexpr uint64 MissingGraphId = ExtraId + 1;

} // namespace

// 고른 것이 없으면 스켈레톤만, 파라미터를 고르면 그 파라미터만 보인다. 기본값은 타입의 칸이다.
TEST(EditorAnimation_GraphDetailsShowsParameters) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers());
    CHECK(bench.HasRow("Animation Graph", "skeleton") &&
          !bench.HasRow("Animation Graph", "parameters"));
    CHECK(bench.rows.Category("Parameter") == 0);
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.ShowMember(speed));
    CHECK(!bench.ShowsNodes() && bench.rows.Category("Animation Graph") == 0);
    CHECK(bench.Shows("Parameter", "Name", "Speed"));
    CHECK(bench.HasRow("Parameter", "Type") && bench.HasRow("Parameter", "Tooltip"));
    REQUIRE(Enter(bench.Cell("Parameter", "DefaultValue").Get(), 2.5) && bench.Settle());
    CHECK(bench.ReadGraph([](const AnimationGraph& graph) noexcept {
        CHECK(graph.parameters.Size() == 1 && graph.parameters[0].defaultValue.x == 2.5f);
    }));

    const uint64 angle = bench.AddParameter("Angle");
    REQUIRE(angle != 0 && bench.ShowMember(angle));
    CHECK(bench.Shows("Parameter", "Name", "Angle"));
    bench.Members().CommitType(angle, AnimationValueType::Vec2);
    REQUIRE(bench.Settle());
    CHECK(bench.HasRow("Parameter", "DefaultValue/X") &&
          bench.HasRow("Parameter", "DefaultValue/Y") &&
          !bench.HasRow("Parameter", "DefaultValue/Z"));
    bench.Members().CommitType(angle, AnimationValueType::Vec3);
    REQUIRE(bench.Settle());
    CHECK(bench.HasRow("Parameter", "DefaultValue/Z"));
    bench.Members().CommitType(angle, AnimationValueType::Bool);
    REQUIRE(bench.Settle());
    REQUIRE(Press(Part<ui::CheckBox>(bench.Cell("Parameter", "DefaultValue"))) && bench.Settle());
    CHECK(bench.ReadGraph([](const AnimationGraph& graph) noexcept {
        CHECK(graph.parameters.Size() == 2 && graph.parameters[1].defaultValue.boolValue);
    }));

    // 타입을 되돌리면 기본값의 칸도 돌아온다. 고른 것을 풀면 에셋이다.
    REQUIRE(bench.Undo() && bench.Undo() && bench.Undo() && bench.Undo());
    CHECK(bench.HasRow("Parameter", "DefaultValue") &&
          !bench.HasRow("Parameter", "DefaultValue/X"));
    bench.Members().Tree()->ClearSelection();
    REQUIRE(bench.Settle() && bench.Members().SelectedKey() == NoAnimationGraphMemberKey);
    CHECK(bench.HasRow("Animation Graph", "skeleton") && bench.rows.Category("Parameter") == 0);
}

// 이름 칸은 Members와 같은 편집을 쓴다. 받지 않는 이름은 그대로 둔다.
TEST(EditorAnimation_GraphDetailsRenamesParameters) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers() && bench.AddParameter("Angle") != 0);
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot) && bench.ShowMember(speed));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Enter("Parameter", "Name", "Pace"));
    CHECK(bench.HasParameters("Angle", "Pace") && bench.ReaderCount("Pace") == 1);
    CHECK(bench.UndoCount() == undos + 1 && bench.Shows("Parameter", "Name", "Pace"));
    REQUIRE(bench.Enter("Parameter", "Name", "Angle"));
    CHECK(bench.HasParameters("Angle", "Pace") && bench.UndoCount() == undos + 1);

    // 치는 동안 까닭을 보이고, Enter로 확정해도 친 글이 남는다. Esc는 되돌린다.
    const SharedPtr<ui::Element> cell = bench.Cell("Parameter", "Name");
    ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
    REQUIRE(box != nullptr && bench.root->TryAddChild(cell) && bench.Frame());
    REQUIRE(bench.screen.app.SetFocus(0, box->Editor()));
    REQUIRE(
        box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = "Angle"}));
    CHECK(box->HasError());
    REQUIRE(bench.screen.Key(input::Key::Enter) && bench.Frame());
    CHECK(box->HasError() && box->Editor().GetText() == "Angle");
    REQUIRE(bench.screen.Key(input::Key::Escape) && bench.Frame());
    CHECK(!box->HasError() && box->Editor().GetText() == "Pace");
    CHECK(bench.root->RemoveChild(*cell));
}

// 초점이 있는 칸도 밖에서 바뀐 이름을 따라간다. 고치지 않고 초점을 잃으면 옛 이름을 되쓰지 않는다.
TEST(EditorAnimation_GraphDetailsFocusedNameFollows) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.ShowMember(speed));
    const SharedPtr<ui::Element> cell = bench.Cell("Parameter", "Name");
    ui::EditableText* const editor = bench.FocusCell(cell);
    REQUIRE(editor != nullptr);
    bench.Members().CommitName(speed, "Pace");
    REQUIRE(bench.Settle());
    CHECK(editor->IsFocused() && editor->GetText() == "Pace");
    REQUIRE(bench.Undo());
    CHECK(editor->IsFocused() && editor->GetText() == "Speed");
    const usize undos = bench.UndoCount();
    REQUIRE(bench.LoseFocus());
    CHECK(bench.HasParameters("Speed") && bench.UndoCount() == undos);

    // 고치던 글은 덮지 않는다. Esc는 지금 이름으로 돌아간다.
    REQUIRE(bench.screen.app.SetFocus(0, *editor));
    REQUIRE(editor->PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = "Rush"}));
    bench.Members().CommitName(speed, "Pace");
    REQUIRE(bench.Settle());
    CHECK(editor->GetText() == "Rush");
    REQUIRE(bench.screen.Key(input::Key::Escape) && bench.Frame());
    CHECK(editor->GetText() == "Pace");
    REQUIRE(bench.LoseFocus());
    CHECK(bench.HasParameters("Pace"));

    // 고친 글은 초점을 잃을 때 확정된다.
    REQUIRE(bench.screen.app.SetFocus(0, *editor));
    REQUIRE(editor->PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = "Rush"}));
    REQUIRE(bench.LoseFocus());
    CHECK(bench.HasParameters("Rush") && editor->GetText() == "Rush");
    CHECK(bench.root->RemoveChild(*cell));
}

// 부르는 그래프가 있어 묻는 이름은 답한 뒤에 바뀐다. 물음이 초점을 가져갔다가 돌려줘도 답이 남는다.
TEST(EditorAnimation_GraphDetailsAsksAboutNames) {
    DetailsBench bench;
    REQUIRE(bench.OpenCalled());
    const uint64 speed = bench.KeyOfParameter("Speed");
    REQUIRE(speed != 0 && bench.ShowMember(speed));
    const SharedPtr<ui::Element> cell = bench.Cell("Parameter", "Name");
    ui::EditableText* const editor = bench.FocusCell(cell);
    REQUIRE(editor != nullptr);
    const usize undos = bench.UndoCount();
    int32 asked = 0;
    for (const bool accepts : {false, true}) {
        REQUIRE(editor->PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = "Pace"}));
        REQUIRE(bench.screen.Key(input::Key::Enter) && bench.Settle());
        CHECK(bench.questions == ++asked && editor->GetText() == "Speed");
        REQUIRE(bench.LoseFocus() && bench.screen.app.SetFocus(0, *editor));
        REQUIRE(bench.Reply(accepts ? ui::AppReturnType::Yes : ui::AppReturnType::No));
        const StringView expected = accepts ? "Pace" : "Speed";
        CHECK(bench.HasParameters(expected, "Angle") && editor->GetText() == expected);
        REQUIRE(bench.LoseFocus() && bench.screen.app.SetFocus(0, *editor));
        CHECK(bench.HasParameters(expected, "Angle") && bench.questions == asked);
    }

    CHECK(bench.UndoCount() == undos + 1);
    CHECK(bench.root->RemoveChild(*cell));
}

// 타입을 바꾸면 읽는 노드도 바뀐다. 끊기는 선이 있으면 먼저 묻는다.
TEST(EditorAnimation_GraphDetailsChangesParameterType) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 speed = bench.AddParameter("Speed");
    REQUIRE(speed != 0 && bench.Drop(speed, EmptySpot));
    const Guid reader = bench.FindNode(FloatParameterKey);
    REQUIRE(bench.AddFromMenu("Blend Two Poses", NodeSpot));
    const Guid blend = bench.FindNode(AnimationTwoWayBlendNodeKey);
    REQUIRE(bench.Connect(reader, "Value", blend, "Weight") && bench.ShowMember(speed));
    const usize undos = bench.UndoCount();
    const auto choose = [&](AnimationValueType type) noexcept {
        const SharedPtr<ui::Element> cell = bench.Cell("Parameter", "Type");
        ui::TextComboBox* const list = Part<ui::TextComboBox>(cell);
        return list != nullptr && list->Select(static_cast<int32>(type)) && bench.Settle();
    };
    REQUIRE(choose(AnimationValueType::Bool));
    CHECK(bench.questions == 1 && bench.UndoCount() == undos);
    REQUIRE(bench.Reply(ui::AppReturnType::No));
    CHECK(bench.FindNode(FloatParameterKey) == reader && bench.EdgeCount() == 1);
    const SharedPtr<ui::Element> kept = bench.Cell("Parameter", "Type");
    REQUIRE(Part<ui::TextComboBox>(kept) != nullptr);
    CHECK(Part<ui::TextComboBox>(kept)->SelectedIndex() ==
          static_cast<int32>(AnimationValueType::Float));

    REQUIRE(choose(AnimationValueType::Bool) && bench.Reply(ui::AppReturnType::Yes));
    CHECK(bench.FindNode(BoolParameterKey) == reader && bench.EdgeCount() == 0);
    CHECK(bench.UndoCount() == undos + 1);
    REQUIRE(bench.Undo());
    CHECK(bench.FindNode(FloatParameterKey) == reader && bench.EdgeCount() == 1);
}

// 입력 pose와 그래프를 고르면 그 노드의 속성이다. 입력 pose의 이름은 전용 칸으로 고친다.
TEST(EditorAnimation_GraphDetailsShowsMemberNodes) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers());
    const uint64 pose = bench.AddInputPose("Base");
    REQUIRE(pose != 0 && bench.ShowMember(pose));
    CHECK(bench.ShowsNodes() && bench.Shows("Input Pose", "Name", "Base"));
    CHECK(!bench.HasRow("Input Pose", "name"));
    REQUIRE(bench.Enter("Input Pose", "Name", "Hips"));
    CHECK(bench.NameOf(pose) == "Hips");

    const uint64 machine = bench.AddMachine(NodeSpot);
    REQUIRE(machine != 0 && bench.ShowMember(machine));
    CHECK(bench.ShowsNodes() && bench.HasRow("State Machine", "maxTransitionsPerFrame"));
    // 주 그래프에는 노드가 없다.
    REQUIRE(bench.ShowMember(bench.Model().Members()[0].key));
    CHECK(!bench.ShowsNodes() && bench.HasRow("Animation Graph", "skeleton"));
}

// 노드의 이름을 고치면 그 이름을 가리키는 노드도 같은 실행 취소 단계에서 바뀐다.
TEST(EditorAnimation_GraphDetailsRenamesNodes) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid use = bench.AddShown("Use Saved Pose", NodeSpot);
    REQUIRE(use != Guid{} && bench.Enter("Saved Pose", "name", "Upper"));
    CHECK(bench.Warns("Saved Pose", "name", "This graph has no saved pose named Upper."));
    const Guid save = bench.AddShown("Save Pose", {-300, 300});
    REQUIRE(save != Guid{} && bench.Enter("Saved Pose", "name", "Upper"));
    REQUIRE(bench.ShowNode(use));
    CHECK(bench.Warns("Saved Pose", "name", {}));

    REQUIRE(bench.ShowNode(save));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Enter("Saved Pose", "name", "  Torso "));
    CHECK(bench.HasProperty(save, "name", "Torso") && bench.HasProperty(use, "name", "Torso"));
    CHECK(bench.UndoCount() == undos + 1 && bench.Shows("Saved Pose", "name", "Torso"));
    REQUIRE(bench.Undo());
    CHECK(bench.HasProperty(save, "name", "Upper") && bench.HasProperty(use, "name", "Upper"));

    // 받지 않는 이름이면 까닭을 알리고 되돌린다.
    const Guid other = bench.AddShown("Save Pose", {-300, 600});
    REQUIRE(other != Guid{});
    const int32 notices = bench.window.notices;
    const usize before = bench.UndoCount();
    REQUIRE(bench.Enter("Saved Pose", "name", "Upper"));
    CHECK(bench.window.notices == notices + 1 && bench.UndoCount() == before);
    CHECK(ShowsAs(bench.window.detail, "Another node already uses this name."));
    CHECK(!bench.Shows("Saved Pose", "name", "Upper"));

    // 둘을 고르면 같은 이름을 줄 수 없어 꺼진다. 쓰는 노드는 함께 고친다.
    CHECK(bench.IsEnabled("Saved Pose", "name"));
    const Guid both[] = {save, other};
    bench.Canvas().SetSelection(both);
    REQUIRE(bench.Settle());
    CHECK(bench.HasRow("Saved Pose", "name") && !bench.IsEnabled("Saved Pose", "name"));
}

// 스켈레톤에 없는 슬롯은 노란 표시가 붙는다. 있는 이름으로 바꾸면 없어진다.
TEST(EditorAnimation_GraphDetailsWarnsAboutSlots) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers() && bench.AddShown("Slot", NodeSpot) != Guid{});
    REQUIRE(bench.Enter("Slot", "slot", "Arms"));
    CHECK(bench.Warns("Slot", "slot", "The skeleton has no slot named Arms."));
    // 이름의 툴팁은 필드의 설명 그대로다.
    CHECK(!bench.HasToolTip("Slot", "slot", "The skeleton has no slot named Arms."));
    REQUIRE(bench.Enter("Slot", "slot", "DefaultSlot"));
    CHECK(bench.Warns("Slot", "slot", {}));
}

// 슬롯 칸 옆의 단추는 Slot Manager를 열고 그 노드의 슬롯을 고른다. 노란 표시가 붙은 칸에도 있다.
// 스켈레톤에 없는 슬롯이면 열기만 한다.
TEST(EditorAnimation_GraphDetailsOpensTheSlotManager) {
    DetailsBench bench;
    REQUIRE(bench.OpenMembers() && bench.AddShown("Slot", NodeSpot) != Guid{});
    REQUIRE(!bench.graphWindow->Docks()->IsOpen(AnimationGraphEditorSlotManagerTab));
    REQUIRE(bench.Enter("Slot", "slot", "Arms"));
    REQUIRE(bench.PressSlotManager());
    CHECK(bench.graphWindow->Docks()->IsOpen(AnimationGraphEditorSlotManagerTab));
    const AnimationSlotTree& tree = *bench.graphWindow->SlotManager()->Tree();
    CHECK(tree.Selected() == nullptr);

    REQUIRE(bench.Enter("Slot", "slot", "DefaultSlot"));
    REQUIRE(bench.PressSlotManager());
    const AnimationSlotTreeItem* const row = tree.Selected();
    REQUIRE(row != nullptr && !row->isGroup);
    CHECK(row->name ==
          bench.registration.Nodes().Documents().Names().TryFind("DefaultSlot").Value());
}

// 에셋 칸은 스켈레톤이 같은 클립만 받는다.
TEST(EditorAnimation_GraphDetailsTakesMatchingClips) {
    DetailsBench bench;
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Gallop", HorseClipId, OtherSkeletonId));
    REQUIRE(bench.OpenMembers() && bench.AddShown("Play Clip", NodeSpot) != Guid{});
    const usize undos = bench.UndoCount();
    CHECK(!bench.DropAsset("Playback", "clip", DetailsBench::Clip("/Game/Gallop", HorseClipId)));
    CHECK(bench.UndoCount() == undos);
    CHECK(bench.DropAsset("Playback", "clip", DetailsBench::Clip("/Game/Walk", WalkId)));
    CHECK(bench.UndoCount() == undos + 1);
}

// 부르는 노드는 배열 대신 파라미터마다 확인란을 보인다. 값을 가진 핀은 "Inputs"에 보인다.
TEST(EditorAnimation_GraphDetailsShowsCallParameters) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller() && bench.ShowNode(bench.call));
    CHECK(!bench.HasRow("Call Graph", "inputs") && !bench.HasRow("Call Graph", "parameters"));
    CHECK(bench.rows.IsNamed(bench.rows.Row("Parameters", "Parameter0"), "Speed"));
    CHECK(bench.rows.IsNamed(bench.rows.Row("Parameters", "Parameter1"), "Angle"));
    CHECK(bench.rows.Category("Inputs") == 0);
    const auto box = [&]() noexcept { return bench.Cell("Parameters", "Parameter0"); };
    CHECK(!IsChecked(box().Get()));
    const SharedPtr<ui::Element> first = box();
    REQUIRE(Press(Part<ui::CheckBox>(first)) && bench.Settle());
    CHECK(bench.HasInput(bench.call, "Speed") && IsChecked(box().Get()));

    const uint64 pin = bench.rows.Row("Inputs", "Pin0");
    REQUIRE(bench.rows.IsNamed(pin, "Speed"));
    CHECK(!bench.rows.CanReset(pin));
    const SharedPtr<ui::Element> value = bench.rows.Cell(pin);
    REQUIRE(Enter(value.Get(), 2.5) && bench.Settle());
    // 값만 바뀌면 행을 다시 짓지 않는다.
    REQUIRE(bench.rows.Row("Inputs", "Pin0") == pin && bench.rows.CanReset(pin));
    bench.rows.Source().OnResetToDefault(pin);
    REQUIRE(bench.Settle());
    CHECK(!bench.rows.CanReset(pin) && Number(value.Get()) == Optional<double>(0.0));

    // 이어진 핀은 고칠 수 없다.
    const uint64 lean = bench.AddParameter("Lean");
    REQUIRE(lean != 0 && bench.Drop(lean, EmptySpot));
    REQUIRE(bench.Connect(bench.FindNode(FloatParameterKey), "Value", bench.call, "Speed"));
    REQUIRE(bench.ShowNode(bench.call));
    const SharedPtr<ui::Element> connected = bench.Cell("Inputs", "Pin0");
    CHECK(HasText(connected.Get(), "Connected"));
    CHECK(Part<ui::NumericEntryBox>(connected) == nullptr);
}

// 부르는 그래프를 바꾸면 핀도 같은 실행 취소 단계에서 맞는다. 자기를 부르는 그래프는 받지 않는다.
TEST(EditorAnimation_GraphDetailsChangesCalledGraph) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller() && bench.SetCalled(AssetId{}) && bench.ShowNode(bench.call));
    CHECK(bench.rows.Category("Parameters") == 0 && !bench.HasInput(bench.call, "Base"));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.DropAsset("Call Graph", "graph", DetailsBench::Graph(CalledPath, bench.called)));
    CHECK(bench.UndoCount() == undos + 1 && bench.HasInput(bench.call, "Base"));
    CHECK(bench.HasRow("Parameters", "Parameter1"));
    REQUIRE(bench.Undo());
    CHECK(!bench.HasInput(bench.call, "Base") && bench.rows.Category("Parameters") == 0);

    REQUIRE(bench.Save() && bench.Settle());
    CHECK(
        !bench.DropAsset("Call Graph", "graph", DetailsBench::Graph(GraphPath, bench.graphAsset)));
    CHECK(!bench.HasInput(bench.call, "Base"));
}

// 여러 노드의 부르는 그래프를 함께 바꾼다. 받지 않으면 모두 그대로이고 까닭을 알린다. 칸을 거치지
// 않은 값도 다시 본다.
TEST(EditorAnimation_GraphDetailsChecksWrittenGraphs) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller() && bench.SetCalled(AssetId{}));
    REQUIRE(bench.AddShown("Call Graph", {-300, 300}) != Guid{});
    const Guid other = *bench.Canvas().Selection().begin();
    const Guid both[] = {bench.call, other};
    bench.Canvas().SetSelection(both);
    REQUIRE(bench.Settle() && bench.ShowsNodes());
    const auto hasInputs = [&](bool expected) noexcept {
        return bench.HasInput(bench.call, "Base") == expected &&
               bench.HasInput(other, "Base") == expected;
    };
    const usize undos = bench.UndoCount();
    int32 notices = bench.window.notices;
    // 대리 객체는 값을 받고, 그래프에 쓸 때 거절한다.
    CHECK(bench.WriteCalled(bench.graphAsset));
    CHECK(bench.UndoCount() == undos && hasInputs(false));
    CHECK(bench.window.notices == ++notices);
    CHECK(ShowsAs(bench.window.detail, "An animation graph cannot call itself"));
    CHECK(bench.WriteCalled(FixedId(MissingGraphId)));
    CHECK(bench.UndoCount() == undos && hasInputs(false));
    CHECK(bench.window.notices == ++notices);
    CHECK(ShowsAs(bench.window.detail, "The animation graph could not be read; see the log"));

    CHECK(bench.WriteCalled(bench.called));
    CHECK(bench.UndoCount() == undos + 1 && hasInputs(true));
    REQUIRE(bench.Undo());
    CHECK(hasInputs(false));
}

// 불린 그래프의 서명이 바뀌면 파라미터의 줄도 바뀐다. 읽을 수 없으면 그렇다는 한 줄이다.
TEST(EditorAnimation_GraphDetailsFollowsCalledSignature) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller() && bench.ShowNode(bench.call));
    REQUIRE(bench.HasRow("Parameters", "Parameter1"));
    const SharedPtr<ui::Element> angle = bench.Cell("Parameters", "Parameter1");
    REQUIRE(bench.DropParameters(1) && bench.Settle());
    CHECK(bench.rows.IsNamed(bench.rows.Row("Parameters", "Parameter0"), "Speed"));
    CHECK(!bench.HasRow("Parameters", "Parameter1"));
    // 앞의 줄에 있던 칸은 다른 파라미터를 바꾸지 않는다.
    const usize undos = bench.UndoCount();
    (void)Press(Part<ui::CheckBox>(angle));
    CHECK(bench.Settle() && bench.UndoCount() == undos);

    REQUIRE(bench.SetCalled(FixedId(MissingGraphId)) && bench.Settle());
    const uint64 notice = bench.rows.Row("Parameters", "Unreadable");
    REQUIRE(notice != 0 && !bench.HasRow("Parameters", "Parameter0"));
    CHECK(HasText(bench.rows.WholeRow(notice).Get(),
                  "The parameters of the called animation graph could not be read."));
}

// 종류가 다른 노드를 함께 고르면 속성을 보이지 않는다.
TEST(EditorAnimation_GraphDetailsMixedKinds) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller());
    const Guid mixed[] = {bench.call, bench.FindNode(AnimationOutputNodeKey)};
    bench.Canvas().SetSelection(mixed);
    REQUIRE(bench.Settle());
    CHECK(bench.ShowsNodes() && !bench.HasRow("Call Graph", "graph"));
    CHECK(bench.rows.Category("Parameters") == 0 && bench.rows.Category("Inputs") == 0);
}

// 읽기 전용이면 이름과 타입과 확인란을 고칠 수 없다.
TEST(EditorAnimation_GraphDetailsReadOnly) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller());
    const uint64 lean = bench.AddParameter("Lean");
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(lean != 0 && document != nullptr && bench.ShowMember(lean));
    // 만들어 둔 칸도 따라간다.
    const SharedPtr<ui::Element> name = bench.Cell("Parameter", "Name");
    const SharedPtr<ui::Element> type = bench.Cell("Parameter", "Type");
    REQUIRE(Part<ui::EditableTextBox>(name) != nullptr && Part<ui::TextComboBox>(type) != nullptr);
    CHECK(!Part<ui::EditableTextBox>(name)->Editor().IsReadOnly());
    document->SetReadOnly(true);
    REQUIRE(bench.Settle());
    CHECK(Part<ui::EditableTextBox>(name)->Editor().IsReadOnly());
    CHECK(!Part<ui::TextComboBox>(type)->IsEnabled());
    REQUIRE(bench.ShowNode(bench.call));
    const SharedPtr<ui::Element> box = bench.Cell("Parameters", "Parameter0");
    CHECK(!Press(Part<ui::CheckBox>(box)));
    document->SetReadOnly(false);
    REQUIRE(bench.Settle());
    CHECK(Press(Part<ui::CheckBox>(box)));
}

// 창을 놓은 뒤의 칸은 아무 일도 하지 않는다.
TEST(EditorAnimation_GraphDetailsCellsAfterRelease) {
    DetailsBench bench;
    REQUIRE(bench.OpenCaller());
    const uint64 lean = bench.AddParameter("Lean");
    REQUIRE(lean != 0 && bench.ShowMember(lean));
    const SharedPtr<ui::Element> name = bench.Cell("Parameter", "Name");
    const SharedPtr<ui::Element> type = bench.Cell("Parameter", "Type");
    REQUIRE(bench.ShowNode(bench.call));
    const SharedPtr<ui::Element> box = bench.Cell("Parameters", "Parameter0");
    REQUIRE(name && type && box && Press(Part<ui::CheckBox>(box)) && bench.Settle());
    const SharedPtr<ui::Element> pin = bench.Cell("Inputs", "Pin0");
    REQUIRE(Part<ui::NumericEntryBox>(pin) != nullptr);
    const usize undos = bench.UndoCount();
    bench.content.release.Execute();
    ui::EditableTextBox* const text = Part<ui::EditableTextBox>(name);
    REQUIRE(text != nullptr && Part<ui::TextComboBox>(type) != nullptr);
    (void)text->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = "Pace"});
    (void)Part<ui::TextComboBox>(type)->Select(0);
    (void)Press(Part<ui::CheckBox>(box));
    (void)Enter(pin.Get(), 2.5);
    CHECK(bench.Frame() && bench.UndoCount() == undos);
}

} // namespace animation_graph_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
