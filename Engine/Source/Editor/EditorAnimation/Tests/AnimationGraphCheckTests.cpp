#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphSignatures.h"
#include "AnimationGraphEditorTestBench.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창의 자동 검사, Messages, 적용한 서명의 시험이다(Docs/Design/AnimationGraph 24.5·24.6절).
namespace animation_graph_check_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

constexpr StringView CalledPath = "/Game/Called";
constexpr StringView CallResultPin = "/Pose";

usize ClipCount(GraphEditorBench& bench) noexcept {
    usize count = 0;
    CHECK(
        bench.ReadGraph([&](const AnimationGraph& graph) noexcept { count = graph.clips.Size(); }));
    return count;
}

bool HasProgram(GraphEditorBench& bench) noexcept {
    bool found = false;
    CHECK(bench.ReadGraph(
        [&](const AnimationGraph& graph) noexcept { found = !graph.program.IsEmpty(); }));
    return found;
}

// 창 하나를 벤치에서 떼어 둔다. 벤치는 그 사이 다른 창을 연다.
struct OtherWindow {
    void Swap(GraphEditorBench& bench) noexcept {
        AssetEditorContent held = Move(content);
        content = Move(bench.content);
        bench.content = Move(held);
        SharedPtr<AnimationGraphWindow> heldWindow = Move(window);
        window = Move(bench.graphWindow);
        bench.graphWindow = Move(heldWindow);
        const AssetId heldAsset = asset;
        asset = bench.graphAsset;
        bench.graphAsset = heldAsset;
    }

    AssetEditorContent content;
    SharedPtr<AnimationGraphWindow> window;
    AssetId asset{};
};

// 입력 pose 하나를 그대로 내는 그래프의 입력 노드 이름을 바꾼다.
bool NameInput(GraphEditorBench& bench, Guid node, StringView name) noexcept {
    nodegraph::NodePropertyWriter writer(bench.screen.allocator,
                                         GeneratedType<AnimationInputPoseProperties>::Schema());
    if (!writer.WriteText("name", name)) {
        return false;
    }

    auto bytes = writer.Finish();
    nodegraph::GraphCommandList list(bench.screen.allocator);
    return bytes && list.SetNodeProperties(bench.Canvas().Graph(), node, bytes.Value().View()) &&
           bench.Execute(list);
}

// 입력 pose "Base"를 내는 그래프를 저장하고 창을 연 채 둔다. 입력 노드를 준다.
Guid OpenCalled(GraphEditorBench& bench) noexcept {
    if (!bench.OpenNew(CalledPath) || !bench.AddFromMenu("Input Pose", {-300, 0})) {
        return {};
    }

    const Guid input = bench.FindNode(AnimationInputPoseNodeKey);
    return NameInput(bench, input, "Base") &&
                   bench.Connect(input, "Pose", bench.FindNode(AnimationOutputNodeKey), "Result") &&
                   bench.Save() && bench.Frame()
               ? input
               : Guid{};
}

// called를 입력 "Base"로 부르고 그 입력에 클립을 잇는 그래프의 창을 연다.
bool OpenCaller(GraphEditorBench& bench, AssetId called) noexcept {
    if (!bench.OpenNew() || !bench.AddFromMenu("Call Graph", {-300, 0}) ||
        !bench.AddFromMenu("Play Clip", {-600, 0})) {
        return false;
    }

    const Guid call = bench.FindNode(AnimationCallGraphNodeKey);
    const Guid clip = bench.FindNode(AnimationClipNodeKey);
    nodegraph::NodePropertyWriter writer(bench.screen.allocator,
                                         GeneratedType<AnimationCallGraphProperties>::Schema());
    const StringView inputs[] = {"Base"};
    if (!writer.WriteText("name", "Upper") || !writer.WriteGuid("graph", called.value) ||
        !writer.WriteTextArray("inputs", inputs)) {
        return false;
    }

    auto bytes = writer.Finish();
    nodegraph::GraphCommandList list(bench.screen.allocator);
    return bytes && list.SetNodeProperties(bench.Canvas().Graph(), call, bytes.Value().View()) &&
           bench.Execute(list) && bench.SetClip(clip, FixedId(WalkId)) &&
           bench.Connect(clip, "Pose", call, "Base") &&
           bench.Connect(call, CallResultPin, bench.FindNode(AnimationOutputNodeKey), "Result");
}

} // namespace

// 고친 다음 프레임에 한 번만 검사한다. 패키지와 실행 취소 목록은 그대로다.
TEST(EditorAnimation_GraphCheckRunsOnceAfterAChange) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    // 결과에 아무것도 잇지 않은 그래프는 오류다.
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Errors);
    CHECK(bench.Checker().ErrorCount() == 1 && bench.Checker().WarningCount() == 0);
    const uint64 opened = bench.Checker().CheckCount();
    CHECK(bench.Frame() && bench.Checker().CheckCount() == opened);
    CHECK(!bench.registration.NeedsFrames());

    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{});
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Valid);
    CHECK(bench.Checker().Diagnostics().IsEmpty() && !bench.Checker().Map().poses.IsEmpty());
    // 새로 고른 에셋이 참조 배열에 든다.
    CHECK(ClipCount(bench) == 1 && HasProgram(bench));

    const uint64 checks = bench.Checker().CheckCount();
    const usize undos = bench.editing.History().UndoCount();
    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    CHECK(bench.Checker().CheckCount() == checks + 1);
    const uint64 generation = bench.assets.Packages().Find(bench.graphAsset)->generation;
    CHECK(bench.Frame() && bench.Checker().CheckCount() == checks + 1);
    CHECK(bench.assets.Packages().Find(bench.graphAsset)->generation == generation);
    CHECK(bench.editing.History().UndoCount() == undos + 1);

    // 실행 취소도 변경이다.
    REQUIRE(bench.Canvas().Model()->Undo().IsSuccess() && bench.Frame());
    CHECK(bench.Checker().CheckCount() == checks + 2);
}

TEST(EditorAnimation_GraphCheckWaitsForADrag) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{});
    const uint64 checks = bench.Checker().CheckCount();
    GraphViewModel& model = *bench.Canvas().Model();
    REQUIRE(model.BeginInteraction(Text::FromValue("Drag"), &bench).IsSuccess());
    nodegraph::NodeLayout place(bench.screen.allocator);
    place.node = clip;
    place.position = {-500, 40};
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.SetLayout(bench.Canvas().Graph(), clip, place));
    REQUIRE(model.UpdateInteraction(&bench, list).IsSuccess() && bench.Frame());
    CHECK(bench.Checker().IsDragging() && bench.Checker().CheckCount() == checks);
    CHECK(!bench.registration.NeedsFrames());
    CHECK(!bench.content.commands->IsEnabled(AnimationGraphEditorCompileCommand));

    REQUIRE(model.CommitInteraction(&bench).IsSuccess() && bench.Frame());
    CHECK(!bench.Checker().IsDragging() && bench.Checker().CheckCount() == checks + 1);
    CHECK(bench.content.commands->IsEnabled(AnimationGraphEditorCompileCommand));
}

// 진단 없이 실패한 검사는 되풀이하지 않는다. 다음 변경이 다시 건다.
TEST(EditorAnimation_GraphCheckReportsFailures) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    bench.updates = false;
    const Guid clip = bench.AddClip(JogId);
    REQUIRE(clip != Guid{} && bench.assets.Packages().Close(FixedId(JogId)));
    REQUIRE(bench.assets.assets.WriteText(bench.assets.assets.project.Root(), "Content/Jog.rasset",
                                          "broken"));
    bench.updates = true;
    REQUIRE(bench.Frame());
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Unknown);
    CHECK(bench.Checker().Error() != ErrorCode::None);
    const uint64 checks = bench.Checker().CheckCount();
    CHECK(bench.Frame() && bench.Checker().CheckCount() == checks);
    const MessageLogListView& messages = *bench.graphWindow->Messages();
    CHECK(messages.VisibleCount() == 0 && !messages.Listing()->ShowsEmptyText());
    CHECK(!messages.Listing()->StatusText().IsEmpty());
    CHECK(bench.Applying().Status() == AnimationGraphApplyStatus::Unknown);

    // Compile은 까닭을 알리고 적용하지 않는다.
    REQUIRE(bench.Applying().HasUnapplied());
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand));
    CHECK(bench.window.notices == 1 && bench.Applying().HasUnapplied());

    REQUIRE(bench.SetClip(clip, FixedId(WalkId)));
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Valid);
    CHECK(bench.Checker().Error() == ErrorCode::None);
}

TEST(EditorAnimation_GraphMessagesGoToTheNode) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    MessageLogListView& messages = *bench.graphWindow->Messages();
    const Guid output = bench.FindNode(AnimationOutputNodeKey);
    REQUIRE(messages.VisibleCount() == 1);
    const MessageLogMessageView line = messages.Listing()->At(0);
    CHECK(line.severity == MessageLogSeverity::Error && !line.text.IsEmpty());
    CHECK(!line.location.name.IsEmpty() && !line.location.HasPath());
    CHECK(messages.Listing()->StatusText().SourcePattern().Find(
              "error", StringComparison::CaseSensitive) != IndexNone);
    StringBuilder<> copied(bench.screen.allocator);
    REQUIRE(messages.Listing()->AppendCopyText(0, copied));
    CHECK(copied.View().StartsWith("Error: "));

    bench.Canvas().ClearSelection();
    messages.OpenMessage(0, true);
    CHECK(bench.Frame() && bench.Canvas().IsSelected(output));

    // 보이는 것이 같으면 고른 줄이 남는다.
    REQUIRE(messages.SelectRow(0));
    const uint64 version = messages.Listing()->Version();
    REQUIRE(bench.MoveNode(output, {100, 40}));
    CHECK(messages.Listing()->Version() == version && messages.CanOpenSelected());

    REQUIRE(bench.AddClip(WalkId) != Guid{});
    CHECK(messages.VisibleCount() == 0 && messages.Listing()->ShowsEmptyText());
    CHECK(messages.Listing()->StatusText().IsEmpty());
}

// 하위 그래프 안의 진단을 열면 그 그래프로 들어가 노드를 고른다.
TEST(EditorAnimation_GraphMessagesOpenSubgraphs) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const Guid main = bench.Canvas().Graph();
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 0}));
    const Guid machine = bench.FindNode(AnimationStateMachineNodeKey);
    REQUIRE(bench.Connect(machine, "Pose", bench.FindNode(AnimationOutputNodeKey), "Result"));
    REQUIRE(bench.DoubleClick(machine) && bench.AddFromMenu("State", {200, 0}));
    const Guid inside = bench.Canvas().Graph();
    const Guid entry = bench.FindNode(AnimationStateEntryNodeKey);
    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    REQUIRE(bench.Canvas().Graph() == main);

    // 들어가는 자리에 상태를 잇지 않았다.
    const Span<const nodegraph::GraphDiagnostic> found = bench.Checker().Diagnostics();
    usize line = IndexNone;
    for (usize index = 0; index < found.Size(); ++index) {
        line = found[index].graph == inside && found[index].node == entry ? index : line;
    }

    REQUIRE(line != IndexNone);
    MessageLogListView& messages = *bench.graphWindow->Messages();
    REQUIRE(messages.Listing()->CanOpen(line));
    messages.OpenMessage(line, true);
    CHECK(bench.Frame() && bench.Canvas().Graph() == inside && bench.Canvas().IsSelected(entry));
}

// 부르는 그래프를 고치는 동안에는 적용한 서명으로 검사하고 저장한다. 적용하면 다시 검사한다.
TEST(EditorAnimation_GraphCheckUsesAppliedSignatures) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    const Guid input = OpenCalled(bench);
    REQUIRE(input != Guid{} && bench.Checker().State() == AnimationGraphCheckState::Valid);
    const AssetId called = bench.graphAsset;
    OtherWindow other;
    other.Swap(bench);
    REQUIRE(OpenCaller(bench, called));
    REQUIRE(bench.Checker().State() == AnimationGraphCheckState::Valid);
    const uint64 checks = bench.Checker().CheckCount();

    // 부르는 그래프의 입력 이름을 바꾸기만 하면 바깥은 그대로다.
    other.Swap(bench);
    REQUIRE(NameInput(bench, input, "Other"));
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Valid);
    CHECK(bench.Applying().HasUnapplied());
    other.Swap(bench);
    CHECK(bench.Frame() && bench.Checker().CheckCount() == checks);
    REQUIRE(bench.Save());
    CHECK(HasProgram(bench));
    CHECK(bench.Frame() && bench.Checker().State() == AnimationGraphCheckState::Valid);

    // 적용하면 바깥 그래프의 입력이 맞지 않는다.
    other.Swap(bench);
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand));
    CHECK(!bench.Applying().HasUnapplied());
    other.Swap(bench);
    CHECK(bench.Frame() && bench.Checker().State() == AnimationGraphCheckState::Errors);

    bench.CloseContent();
    other.Swap(bench);
}

TEST(EditorAnimation_GraphSignaturesFollowTheWindow) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    const Guid input = OpenCalled(bench);
    REQUIRE(input != Guid{});
    AnimationGraphSignatures& signatures = bench.registration.Signatures();
    const AnimationDocumentNodeRegistry& nodes = bench.registration.Nodes().Documents();
    REQUIRE(signatures.View(nodes).Size() == 1);
    CHECK(signatures.View(nodes)[0].graph == bench.graphAsset);
    const uint64 first = signatures.RevisionOf(bench.graphAsset);
    CHECK(first != 0 && signatures.RevisionOf(FixedId(WalkId)) == 0);

    // 고치기만 하면 그대로이고, 적용하거나 저장하면 다시 읽는다.
    REQUIRE(NameInput(bench, input, "Other"));
    CHECK(signatures.RevisionOf(bench.graphAsset) == first);
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand));
    const uint64 applied = signatures.RevisionOf(bench.graphAsset);
    CHECK(applied > first);
    REQUIRE(bench.Save() && bench.Frame());
    CHECK(signatures.RevisionOf(bench.graphAsset) > applied);

    bench.CloseContent();
    CHECK(signatures.View(nodes).IsEmpty() && signatures.RevisionOf(bench.graphAsset) == 0);
}

} // namespace animation_graph_check_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
