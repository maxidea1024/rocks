#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphNodeActions.h"
#include "AnimationGraphCallTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 노드 메뉴의 명령 시험이다(Docs/Design/AnimationGraph 24.8.2절).
namespace animation_graph_node_actions_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using nodegraph::PinDirection;

namespace {

constexpr StringView ParameterMenu = "Add Missing Parameter Pins";

struct ActionsBench : CallBench {
    ui::CommandList& Commands() noexcept {
        return *content.commands;
    }

    // node를 고르고 명령을 실행한다. 꺼져 있으면 거짓이다.
    bool Run(Guid node, Guid command) noexcept {
        return Select(node) && Commands().IsEnabled(command) && Commands().Execute(command) &&
               Settle();
    }

    bool OpenNode(Guid node) noexcept {
        return Select(node) && Canvas().OpenNodeContextMenu(node, {}).IsOk() && Frame();
    }

    bool OpenPin(Guid node, StringView pin, PinDirection direction = PinDirection::Input) noexcept {
        auto name = assets.env.names.TryIntern(pin);
        Canvas().CloseContextMenu();
        return name && Canvas().OpenPinContextMenu({node, name.Value(), direction}, {}).IsOk() &&
               Frame();
    }

    // 열린 메뉴의 줄이다. 없으면 null이다.
    ui::MenuRow* Row(StringView label) noexcept {
        return BlendWindowBench::FindRow(Canvas().OpenedContextMenu(), label);
    }

    bool Choose(StringView label) noexcept {
        ui::MenuRow* const row = Row(label);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        return Settle();
    }

    // 빠진 파라미터의 하위 메뉴를 펼친다. 꺼져 있으면 null이다.
    ui::Element* OpenParameterMenu(Guid node) noexcept {
        ui::MenuRow* const row = OpenNode(node) ? Row(ParameterMenu) : nullptr;
        if (row == nullptr || !row->IsEnabled()) {
            return nullptr;
        }

        row->Invoke();
        return Frame() ? row->MenuContent() : nullptr;
    }

    bool ChooseParameter(Guid node, StringView label) noexcept {
        ui::MenuRow* const row = BlendWindowBench::FindRow(OpenParameterMenu(node), label);
        if (row == nullptr) {
            return false;
        }

        row->Invoke();
        return Settle();
    }

    // Angle 핀에 Float 파라미터 노드를 이은 뒤 불린 그래프에서 Angle을 뺀다.
    bool LoseAngle() noexcept {
        const uint64 lean = AddParameter("Lean");
        if (!ChooseParameter(call, "Angle") || lean == 0 || !Drop(lean, EmptySpot)) {
            return false;
        }

        const Guid source = FindNode("Animation.Parameter.Float");
        return Connect(source, "Value", call, "Angle") && EdgeCount() == 1 && DropParameters(1);
    }

    ui::MessageDialog* Dialog() noexcept {
        return modals->isOpen ? ui::ElementCast<ui::MessageDialog>(modals->content.Get()) : nullptr;
    }
};

} // namespace

// 클립을 재생하는 노드를 같은 자리의 표본 노드로 바꾸고 되돌린다. 선과 선택이 남는다.
TEST(EditorAnimation_GraphNodeActionsConvert) {
    ActionsBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{} && bench.OpenNode(clip));
    CHECK(bench.Row("Convert to Sample Clip") != nullptr);
    CHECK(bench.Row("Convert to Play Clip") == nullptr &&
          bench.Row("Convert to Sample Blend") == nullptr && bench.Row("Add Pose Pin") == nullptr &&
          bench.Row("Refresh Pins") == nullptr && bench.Row(ParameterMenu) == nullptr);
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Choose("Convert to Sample Clip"));
    CHECK(bench.FindNode(AnimationClipSampleNodeKey) == clip && bench.EdgeCount() == 1);
    CHECK(bench.UndoCount() == undos + 1 && bench.Canvas().IsSelected(clip));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorConvertToSampleClipCommand));

    REQUIRE(bench.Undo());
    CHECK(bench.FindNode(AnimationClipNodeKey) == clip && bench.EdgeCount() == 1);
    REQUIRE(bench.Redo());
    REQUIRE(bench.Run(clip, AnimationGraphEditorConvertToPlayClipCommand));
    CHECK(bench.FindNode(AnimationClipNodeKey) == clip && bench.EdgeCount() == 1);
}

// 고른 것 가운데 바꿀 수 있는 것을 한 번에 바꾼다.
TEST(EditorAnimation_GraphNodeActionsConvertTheSelection) {
    ActionsBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid first = bench.AddClip(WalkId);
    REQUIRE(first != Guid{} && bench.AddFromMenu("Play Clip", {-300, 300}));
    // 메뉴로 만든 노드는 골라진 채다(노드 배열은 id 차례라 만든 차례를 모른다).
    REQUIRE(bench.Canvas().Selection().Count() == 1);
    const Guid second = *bench.Canvas().Selection().begin();
    const Guid result = bench.FindNode(AnimationOutputNodeKey);
    REQUIRE(second != first);
    const Guid nodes[] = {first, second, result};
    bench.Canvas().SetSelection(nodes);
    REQUIRE(bench.Commands().Execute(AnimationGraphEditorConvertToSampleClipCommand) &&
            bench.Settle());
    CHECK(bench.FindNode(AnimationClipNodeKey) == Guid{} && bench.NodeCount() == 3);
    CHECK(bench.Canvas().Selection().Count() == 3 && bench.EdgeCount() == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.FindNode(AnimationClipSampleNodeKey) == Guid{});
}

// 노드 하나의 입력을 끝에 더하고, 핀의 메뉴로 그 입력을 뺀다.
TEST(EditorAnimation_GraphNodeActionsChangeInputs) {
    ActionsBench bench;
    REQUIRE(bench.OpenMembers() && bench.AddFromMenu("Blend Multiple Poses", NodeSpot));
    const Guid blend = bench.FindNode(AnimationMultiBlendNodeKey);
    REQUIRE(bench.OpenNode(blend) && bench.Choose("Add Pose Pin"));
    CHECK(bench.HasInput(blend, "Pose2") && !bench.HasInput(blend, "Pose3"));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorAddCurvePinCommand));

    // 이어지지 않은 출력 핀에는 메뉴가 없다.
    REQUIRE(bench.Connect(blend, "Pose", bench.FindNode(AnimationOutputNodeKey), "Result"));
    REQUIRE(bench.OpenPin(blend, "Pose", PinDirection::Output));
    CHECK(bench.Row("Remove Pose Pin") == nullptr);
    REQUIRE(bench.OpenPin(blend, "Weight0") && bench.Choose("Remove Pose Pin"));
    REQUIRE(bench.OpenPin(blend, "Pose1") && bench.Choose("Remove Pose Pin"));
    CHECK(bench.HasInput(blend, "Pose0") && !bench.HasInput(blend, "Pose1"));
    // 하나는 남는다.
    REQUIRE(bench.OpenPin(blend, "Pose0") && bench.Row("Remove Pose Pin") != nullptr);
    CHECK(!bench.Row("Remove Pose Pin")->IsEnabled());

    REQUIRE(bench.AddFromMenu("Modify Curves", {-300, 400}));
    const Guid curves = bench.FindNode(AnimationModifyCurvesNodeKey);
    REQUIRE(bench.Run(curves, AnimationGraphEditorAddCurvePinCommand));
    CHECK(bench.HasInput(curves, "Value0"));
    // 뺄 수 없고 이어지지도 않은 핀에는 메뉴가 없다.
    CHECK(bench.HasInput(curves, "Alpha") && !bench.OpenPin(curves, "Alpha"));
    REQUIRE(bench.OpenPin(curves, "Value0") && bench.Choose("Remove Curve Pin"));
    CHECK(!bench.HasInput(curves, "Value0"));

    // 둘을 고르면 하나에만 더할 수 없어 꺼진다.
    const Guid both[] = {blend, curves};
    bench.Canvas().SetSelection(both);
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorAddPosePinCommand));
}

// 읽기 전용이면 고치는 명령은 꺼지고 에셋은 열 수 있다.
TEST(EditorAnimation_GraphNodeActionsReadOnly) {
    ActionsBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{} && bench.Select(clip));
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    REQUIRE(bench.Settle() && bench.Select(clip));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorConvertToSampleClipCommand));
    CHECK(bench.Commands().IsEnabled(AnimationGraphEditorOpenAssetCommand));
    document->SetReadOnly(false);
}

// 에셋을 고르지 않은 노드에서는 여는 명령이 꺼지고, 에셋을 쓰지 않는 노드의 메뉴에는 없다.
TEST(EditorAnimation_GraphNodeActionsOpenAsset) {
    ActionsBench bench;
    REQUIRE(bench.OpenMembers());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{} && bench.OpenNode(clip));
    REQUIRE(bench.Row("Open Asset") != nullptr);
    CHECK(bench.Row("Open Asset")->IsEnabled());
    REQUIRE(bench.SetClip(clip, AssetId{}) && bench.OpenNode(clip));
    REQUIRE(bench.Row("Open Asset") != nullptr);
    CHECK(!bench.Row("Open Asset")->IsEnabled());
    REQUIRE(bench.OpenNode(bench.FindNode(AnimationOutputNodeKey)));
    CHECK(bench.Row("Open Asset") == nullptr);
}

// 부르는 노드의 핀을 불린 그래프에 맞춘다. 끊기는 선이 없으면 묻지 않는다.
TEST(EditorAnimation_GraphNodeActionsRefreshPins) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller());
    CHECK(!bench.HasInput(bench.call, "Base"));
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand));
    CHECK(bench.HasInput(bench.call, "Base") && !bench.HasInput(bench.call, "Speed"));
    CHECK(!bench.modals->isOpen);

    const usize undos = bench.UndoCount();
    const int32 notices = bench.window.notices;
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand));
    CHECK(bench.UndoCount() == undos && bench.window.notices == notices + 1);
    CHECK(ShowsAs(bench.window.notice, "The pins are already up to date"));
    CHECK(bench.window.state == ui::NotificationCompletionState::None);

    // 그래프를 고르지 않으면 맞출 것이 없다.
    REQUIRE(bench.SetCalled(AssetId{}) && bench.Settle() && bench.Select(bench.call));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorRefreshPinsCommand));
    CHECK(bench.OpenParameterMenu(bench.call) == nullptr);
}

// 핀이 없는 파라미터를 하나씩, 또는 모두 핀으로 낸다.
TEST(EditorAnimation_GraphNodeActionsAddParameterPins) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller());
    ui::Element* const menu = bench.OpenParameterMenu(bench.call);
    REQUIRE(menu != nullptr);
    CHECK(BlendWindowBench::FindRow(menu, "All") != nullptr &&
          BlendWindowBench::FindRow(menu, "Speed") != nullptr &&
          BlendWindowBench::FindRow(menu, "Base") == nullptr);
    REQUIRE(bench.ChooseParameter(bench.call, "Angle"));
    CHECK(bench.HasInput(bench.call, "Angle") && !bench.HasInput(bench.call, "Speed"));
    REQUIRE(bench.ChooseParameter(bench.call, "All"));
    CHECK(bench.HasInput(bench.call, "Angle") && bench.HasInput(bench.call, "Speed"));
    // 더할 것이 없으면 꺼진다.
    CHECK(bench.OpenParameterMenu(bench.call) == nullptr);
    REQUIRE(bench.Undo());
    CHECK(!bench.HasInput(bench.call, "Speed"));
}

// 없어진 파라미터의 핀은 다른 파라미터를 더해도 선과 함께 남는다.
TEST(EditorAnimation_GraphNodeActionsKeepLostPins) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller() && bench.LoseAngle() && bench.Settle());
    REQUIRE(bench.ChooseParameter(bench.call, "Speed"));
    CHECK(bench.HasInput(bench.call, "Speed") && bench.HasInput(bench.call, "Angle"));
    CHECK(bench.EdgeCount() == 1);
}

// 끊기는 선이 있으면 먼저 묻는다.
TEST(EditorAnimation_GraphNodeActionsAskBeforeLosingConnections) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller() && bench.LoseAngle() && bench.Settle());
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand));
    REQUIRE(bench.Dialog() != nullptr);
    CHECK(bench.UndoCount() == undos);
    // Yes, No 순서다.
    REQUIRE(bench.Dialog()->PressButton(1) && bench.Settle());
    CHECK(!bench.modals->isOpen && bench.EdgeCount() == 1 && bench.UndoCount() == undos);

    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand));
    REQUIRE(bench.Dialog() != nullptr && bench.Dialog()->PressButton(0) && bench.Settle());
    CHECK(bench.EdgeCount() == 0 && !bench.HasInput(bench.call, "Angle"));
    CHECK(bench.HasInput(bench.call, "Base") && bench.UndoCount() == undos + 1);

    // 실행 취소하면 다시 물을 것이 생긴다. 창을 놓으면 답 없이 닫힌다.
    REQUIRE(bench.Undo() && bench.EdgeCount() == 1);
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand) && bench.modals->isOpen);
    bench.content.release.Execute();
    CHECK(!bench.modals->isOpen && bench.UndoCount() == undos);
}

// 묻는 동안 물은 노드가 사라지면 Yes를 눌러도 아무 일도 없고 알리지도 않는다.
TEST(EditorAnimation_GraphNodeActionsAskedNodeDisappears) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller() && bench.LoseAngle() && bench.Settle());
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand) && bench.Dialog());
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.RemoveNodes(bench.Canvas().Graph(), Span<const Guid>(&bench.call, 1)).IsOk());
    REQUIRE(bench.Execute(list));
    const usize undos = bench.UndoCount();
    const auto notices = bench.window.notices;
    REQUIRE(bench.Dialog() != nullptr && bench.Dialog()->PressButton(0) && bench.Settle());
    CHECK(bench.UndoCount() == undos && bench.window.notices == notices);
    CHECK(!bench.modals->isOpen);
}

// 물음이 떠 있는 동안 그래프의 세션이 닫히면 물음도 닫힌다.
TEST(EditorAnimation_GraphNodeActionsSessionCloses) {
    ActionsBench bench;
    REQUIRE(bench.OpenCaller() && bench.LoseAngle() && bench.Settle());
    REQUIRE(bench.Run(bench.call, AnimationGraphEditorRefreshPinsCommand) && bench.modals->isOpen);
    REQUIRE(bench.graphs.CloseSessions(bench.registration.Nodes().Documents().Registry()));
    bench.graphWindow->NodeActions()->Update();
    CHECK(!bench.modals->isOpen);
}

} // namespace animation_graph_node_actions_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
