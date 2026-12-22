#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorWindow.h"

#include "EditorAudioLog.h"
#include "SoundPreviewPlayer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraph/GraphDocument.h>
#include <UiFramework/Application/Commands.h>

// SoundGraph 편집기 창의 셸 self-test 검사다(Docs/Design/AudioSystem 3.60a.4절). 창 명령과 노드
// 메뉴를 사용자와 같은 길로 돌린다.
namespace rocks::editor {

namespace {

// 보기 가운데 판정의 허용 차이다(그래프 단위).
constexpr float CenterTolerance = 1.0f;
// 노드 메뉴에서 고르는 항목이다. 그래프와 Patch 둘 다 쓸 수 있다.
constexpr StringView SelfCheckNode = "Gain";

// 검사하는 동안 OS 클립보드를 대신하는 글이다. 함수가 값을 받지 않아 지역 글을 여기로 가리킨다.
String* selfCheckClipboard = nullptr;

Result<void> ReadSelfCheckClipboard(String& output) noexcept {
    return selfCheckClipboard != nullptr ? output.TryAppend(selfCheckClipboard->View())
                                         : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> WriteSelfCheckClipboard(StringView text) noexcept {
    return selfCheckClipboard != nullptr ? selfCheckClipboard->TryAssign(text)
                                         : Result<void>::Failure(ErrorCode::NotReady);
}

bool Expect(bool condition, StringView what) noexcept {
    if (!condition) {
        Log::Error(LogEditorAudio, "Sound graph editor self check failed: {Check}", what);
    }

    return condition;
}

bool SamePositions(const Array<Vec2>& left, const Array<Vec2>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

} // namespace

bool SoundGraphEditorWindow::CountNodes(usize& count) const noexcept {
    count = 0;
    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    const Guid shown = canvas_->Graph();
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        if (graph.id == shown) {
            count = graph.nodes.Size();
            return true;
        }
    }

    return false;
}

bool SoundGraphEditorWindow::ReadPositions(Array<Vec2>& positions) const noexcept {
    positions.Clear();
    auto read = canvas_->Model()->Read();
    if (!read) {
        return false;
    }

    for (const nodegraph::GraphLayout& graph : read.Value().Layout().graphs) {
        for (const nodegraph::NodeLayout& node : graph.nodes) {
            if (!positions.TryPushBack(node.position)) {
                return false;
            }
        }
    }

    return true;
}

bool SoundGraphEditorWindow::AddNodeFromMenu(StringView displayName) noexcept {
    const Vec2 center = canvas_->View().PanelToGraph(canvas_->GetGeometry().size * 0.5f);
    if (!canvas_->OpenActionMenu(center, {})) {
        return false;
    }

    GraphActionMenu* menu = canvas_->OpenedActionMenu();
    for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
        if (menu->EntryAt(at).displayName == displayName) {
            return menu->ChooseEntry(at);
        }
    }

    canvas_->CloseActionMenu();
    return false;
}

bool SoundGraphEditorWindow::SelfCheckView() noexcept {
    const ui::CommandList& commands = *commands_;
    const int32 zoom = canvas_->View().zoomLevel;
    const bool went = commands.Execute(SoundGraphEditorHomeCommand);
    Vec2 target(0.0f, 0.0f);
    if (canvas_->Selection().Count() == 1) {
        if (const auto bounds = canvas_->NodeBounds(*canvas_->Selection().begin())) {
            target = bounds->Center();
        }
    }

    const Vec2 center = canvas_->View().Center(canvas_->GetGeometry().size);
    bool passed = Expect(went && canvas_->View().zoomLevel == zoom &&
                             (center - target).Length() < CenterTolerance,
                         "Home centres the output node, or the origin without one, and keeps the "
                         "zoom");
    canvas_->ClearSelection();
    passed = Expect(commands.Execute(SoundGraphEditorLineWiresCommand) &&
                        canvas_->WireShape() == GraphWireShape::Line &&
                        commands.IsChecked(SoundGraphEditorLineWiresCommand) &&
                        commands.Execute(SoundGraphEditorCurveWiresCommand) &&
                        canvas_->WireShape() == GraphWireShape::Curve &&
                        commands.IsChecked(SoundGraphEditorCurveWiresCommand),
                    "the wire commands change and check the wire shape") &&
             passed;
    return passed;
}

bool SoundGraphEditorWindow::SelfCheckEdits() noexcept {
    const ui::CommandList* generic = canvas_->Commands();
    const SharedPtr<ui::CommandList> graph = ElementCommands();
    usize before = 0;
    usize nodes = 0;
    if (!Expect(generic != nullptr && graph && CountNodes(before),
                "the sound graph and its canvas commands can be used")) {
        return false;
    }

    // 메뉴로 노드 하나를 더하고, 그 노드를 복사해 붙인다.
    canvas_->ClearSelection();
    if (!Expect(AddNodeFromMenu(SelfCheckNode) && CountNodes(nodes) && nodes == before + 1 &&
                    canvas_->Selection().Count() == 1,
                "the node menu adds one selected node")) {
        return false;
    }

    const GraphCanvasClipboard original = canvas_->Clipboard();
    String copied(allocator_);
    selfCheckClipboard = &copied;
    GraphCanvasClipboard memory = original;
    memory.platform.readClipboardText = &ReadSelfCheckClipboard;
    memory.platform.writeClipboardText = &WriteSelfCheckClipboard;
    canvas_->SetClipboard(memory);
    const bool pasted = generic->Execute(GenericCopyCommand) &&
                        generic->Execute(GenericPasteCommand) && CountNodes(nodes) &&
                        nodes == before + 2;
    canvas_->SetClipboard(original);
    selfCheckClipboard = nullptr;
    bool passed = Expect(pasted, "Copy and Paste add a copy of the selected node");

    // 겹쳐 놓인 두 노드를 정렬하고 되돌린다. 정렬은 잰 크기를 쓰므로 새 노드를 먼저 배치한다.
    canvas_->ClearSelection();
    passed = Expect(canvas_->Arrange(canvas_->GetGeometry()).IsOk(),
                    "the canvas lays out the new nodes") &&
             passed;
    Array<Vec2> placed(allocator_);
    Array<Vec2> arranged(allocator_);
    Array<Vec2> restored(allocator_);
    const bool moved = ReadPositions(placed) && graph->Execute(GraphAutoArrangeCommand) &&
                       ReadPositions(arranged) && !SamePositions(placed, arranged);
    passed = Expect(moved, "Auto Arrange moves the sound graph nodes") && passed;
    if (moved) {
        passed = Expect(canvas_->UndoEdit() && ReadPositions(restored) &&
                            SamePositions(placed, restored),
                        "one undo restores the arrangement") &&
                 passed;
    }

    if (pasted) {
        passed = Expect(canvas_->UndoEdit() && CountNodes(nodes) && nodes == before + 1,
                        "one undo removes the pasted node") &&
                 passed;
    }

    passed = Expect(canvas_->UndoEdit() && CountNodes(nodes) && nodes == before,
                    "one undo removes the node made from the menu") &&
             passed;
    canvas_->ClearSelection();
    return passed;
}

bool SoundGraphEditorWindow::SelfCheckPlayback() noexcept {
    const ui::CommandList& commands = *commands_;
    if (kind_ == SoundGraphEditorKind::Patch) {
        return Expect(!commands.IsEnabled(SoundGraphEditorPlayCommand) &&
                          !commands.IsEnabled(SoundGraphEditorTogglePlaybackCommand),
                      "a sound graph patch cannot be played");
    }

    const bool played = commands.Execute(SoundGraphEditorPlayCommand) &&
                        player_->IsPlaying(asset_) &&
                        commands.IsEnabled(SoundGraphEditorStopCommand);
    const bool stopped = commands.Execute(SoundGraphEditorTogglePlaybackCommand) &&
                         !player_->IsPlaying(asset_) &&
                         !commands.IsEnabled(SoundGraphEditorStopCommand);
    return Expect(played, "Play starts the sound graph") &&
           Expect(stopped, "Toggle Playback stops the playing sound graph");
}

bool SoundGraphEditorWindow::SelfCheck() noexcept {
    if (!Expect(canvas_ && canvas_->Model() && commands_,
                "the sound graph editor window has its graph and commands")) {
        return false;
    }

    bool passed = SelfCheckView();
    if (!canvas_->Model()->IsReadOnly()) {
        passed = SelfCheckEdits() && passed;
    }

    return SelfCheckPlayback() && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
