#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/MessageLog/MessageLogListView.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창의 Compile, 미리 보기, 저장, 닫기 전 물음의 시험이다(Docs/Design/AnimationGraph 24.5절).
namespace animation_graph_applying_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

// 물음을 적어 두고 시험이 답한다.
struct Questions {
    explicit Questions(AnimationGraphApplying& applying) noexcept {
        applying.SetQuestionHook(AnimationGraphApplying::QuestionHook::CreateLambda(
            [this](AnimationGraphQuestionKind asked, const Text& shown,
                   AnimationGraphQuestion::Answer&& reply) noexcept {
                ++count;
                kind = asked;
                message = shown.Clone();
                answer = Move(reply);
            }));
    }

    void Reply(ui::AppReturnType value) noexcept {
        const AnimationGraphQuestion::Answer reply = Move(answer);
        answer = {};
        reply.ExecuteIfBound(value);
    }

    AnimationGraphQuestion::Answer answer;
    AnimationGraphQuestionKind kind = AnimationGraphQuestionKind::Failed;
    Text message;
    int32 count = 0;
};

// 닫기 물음의 답을 적는다.
struct CloseReply {
    AssetEditorCloseReply Take() noexcept {
        return AssetEditorCloseReply::CreateLambda([this](bool accepted) noexcept {
            ++count;
            last = accepted;
        });
    }

    int32 count = 0;
    bool last = false;
};

// 클립 하나를 재생하는 그래프를 저장해 둔 창이다. 클립 노드를 준다.
Guid OpenSaved(GraphEditorBench& bench) noexcept {
    if (!bench.ready || !bench.Register() || !bench.OpenNew()) {
        return {};
    }

    const Guid clip = bench.AddClip(WalkId);
    return clip != Guid{} && bench.Save() && bench.Frame() ? clip : Guid{};
}

ObjectHandle ShownClip(GraphEditorBench& bench) noexcept {
    ObjectHandle clip;
    CHECK(bench.ReadGraph([&](const AnimationGraph& graph) noexcept {
        clip = graph.clips.Size() == 1 ? graph.clips[0] : ObjectHandle();
    }));
    return clip;
}

} // namespace

// 검사를 통과한 새 내용만 미리 보기에 쓴다. 자리만 옮기거나 Compile만 누르면 재생이 이어진다.
TEST(EditorAnimation_GraphPreviewFollowsCheckedContent) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    AnimationGraphApplying& applying = bench.Applying();
    REQUIRE(applying.HasPreview() && applying.ShownAsset() != bench.graphAsset);
    const uint32 writes = bench.PreviewWrites();
    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    CHECK(bench.PreviewWrites() == writes + 1);
    REQUIRE(bench.MoveNode(clip, {-420, 60}));
    CHECK(bench.PreviewWrites() == writes + 1);
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand) && bench.Frame());
    CHECK(bench.PreviewWrites() == writes + 1);

    // 오류가 있는 동안에는 앞의 그래프를 계속 재생한다. 같은 내용으로 돌아오면 다시 쓰지 않는다.
    REQUIRE(bench.SetClip(clip, AssetId{}));
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Errors);
    CHECK(bench.PreviewWrites() == writes + 1);
    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    CHECK(bench.PreviewWrites() == writes + 1);
    REQUIRE(bench.SetClip(clip, FixedId(WalkId)));
    CHECK(bench.PreviewWrites() == writes + 2);
}

// 처음 저장한 그래프의 미리 보기는 한 번만 쓴다. 저장하기 전에는 쓸 수 없다.
TEST(EditorAnimation_GraphFirstPreviewIsWrittenOnce) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenUnsaved());
    REQUIRE(bench.AddClip(WalkId) != Guid{});
    CHECK(bench.PreviewWrites() == 0 && !bench.Applying().HasPreview());
    CHECK(!bench.registration.NeedsFrames());
    REQUIRE(bench.Save() && bench.Frame());
    CHECK(bench.PreviewWrites() == 1 && bench.Applying().HasPreview());
    CHECK(bench.Frame() && bench.PreviewWrites() == 1);
}

// 오류가 있는 채 처음 저장하면 고칠 때까지 미리 보기가 없다.
TEST(EditorAnimation_GraphFirstPreviewWaitsForAValidGraph) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenUnsaved() && bench.Frame());
    REQUIRE(bench.Checker().State() == AnimationGraphCheckState::Errors);
    REQUIRE(bench.Save() && bench.Frame() && bench.Frame());
    CHECK(bench.PreviewWrites() == 0 && !bench.Applying().HasPreview());
    CHECK(bench.Applying().ShownAsset() == bench.graphAsset);
    REQUIRE(bench.AddClip(WalkId) != Guid{} && bench.Frame());
    CHECK(bench.PreviewWrites() == 1 && bench.Applying().HasPreview());
}

// 미리 보기가 밀린 채 노드 등록부가 바뀌면 더 재촉하지 않는다. 다시 검사할 수 없어 적용하지 않고,
// 버리고 닫을 수는 있다.
TEST(EditorAnimation_GraphClosedSessionCannotApply) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    bench.previews.isUpdating = true;
    REQUIRE(bench.SetClip(clip, FixedId(RunId)) && bench.registration.NeedsFrames());
    NamePool other(bench.screen.allocator);
    REQUIRE(other.Initialize());
    REQUIRE(bench.registration.Nodes().Prepare(&other, &bench.graphs));
    // 노드를 보이던 Details가 둘째 프레임의 끝에 비므로, 창은 셋째 프레임에 따라온다.
    CHECK(bench.Frame() && bench.Frame() && bench.Frame() && !bench.registration.NeedsFrames());

    Questions questions(bench.Applying());
    CloseReply reply;
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    CHECK(questions.kind == AnimationGraphQuestionKind::ApplyBeforeClose);
    questions.Reply(ui::AppReturnType::Yes);
    CHECK(questions.count == 2 && questions.kind == AnimationGraphQuestionKind::Failed);
    CHECK(bench.Checker().Error() == ErrorCode::NotReady && bench.Applying().HasUnapplied());
    questions.Reply(ui::AppReturnType::Ok);
    CHECK(reply.count == 1 && !reply.last);
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    questions.Reply(ui::AppReturnType::No);
    CHECK(reply.count == 2 && reply.last && !bench.Applying().HasUnapplied());
    bench.CloseContent();
    bench.registration.Release();
}

// 앞의 미리 보기가 나오는 중이면 기다렸다가 마지막 내용만 쓴다.
TEST(EditorAnimation_GraphPreviewWaitsForTheLastOne) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    const uint32 writes = bench.PreviewWrites();
    bench.previews.isUpdating = true;
    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    CHECK(bench.PreviewWrites() == writes && bench.registration.NeedsFrames());
    REQUIRE(bench.SetClip(clip, FixedId(JogId)));
    CHECK(bench.PreviewWrites() == writes);
    // 기다리는 동안 오류가 생기면 보낼 것이 없다. 고른 노드의 Details는 그리는 동안 문서를
    // 따라가므로 한 프레임 뒤에 멈춘다.
    REQUIRE(bench.SetClip(clip, AssetId{}) && bench.Frame());
    CHECK(bench.PreviewWrites() == writes && !bench.registration.NeedsFrames());
    REQUIRE(bench.SetClip(clip, FixedId(JogId)));
    bench.previews.isUpdating = false;
    REQUIRE(bench.Frame());
    CHECK(bench.PreviewWrites() == writes + 1 && !bench.registration.NeedsFrames());
}

// 쓰지 못한 미리 보기는 다음 변경까지 되풀이하지 않는다.
TEST(EditorAnimation_GraphPreviewStopsAfterAFailure) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    bench.previews.previewError = ErrorCode::IoError;
    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    const uint32 writes = bench.PreviewWrites();
    CHECK(bench.Frame() && bench.PreviewWrites() == writes && !bench.registration.NeedsFrames());
    bench.previews.previewError = ErrorCode::None;
    REQUIRE(bench.SetClip(clip, FixedId(JogId)));
    CHECK(bench.PreviewWrites() == writes + 1);
}

TEST(EditorAnimation_GraphCompileApplies) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    const ui::CommandList& commands = *bench.content.commands;
    AnimationGraphApplying& applying = bench.Applying();
    CHECK(applying.Status() == AnimationGraphApplyStatus::Applied && !applying.HasUnapplied());
    const ui::VectorImageKey appliedIcon = commands.IconOf(AnimationGraphEditorCompileCommand);
    const Text appliedTip = commands.Describe(AnimationGraphEditorCompileCommand);

    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    CHECK(applying.Status() == AnimationGraphApplyStatus::Unapplied);
    CHECK(bench.content.hasUnapplied.Execute());
    CHECK(!(commands.IconOf(AnimationGraphEditorCompileCommand) == appliedIcon));
    CHECK(commands.Describe(AnimationGraphEditorCompileCommand).SourcePattern() !=
          appliedTip.SourcePattern());

    const usize undos = bench.editing.History().UndoCount();
    const uint32 copies = bench.previews.useCalls;
    REQUIRE(commands.Execute(AnimationGraphEditorCompileCommand));
    CHECK(applying.Status() == AnimationGraphApplyStatus::Applied);
    CHECK(!bench.content.hasUnapplied.Execute());
    CHECK(bench.previews.useCalls == copies + 1 && bench.window.notices == 0);
    CHECK(bench.editing.History().UndoCount() == undos);
    CHECK(!bench.content.docks->IsOpen(AnimationGraphEditorMessagesTab));
}

// 적용하지 못하면 까닭을 알리고 적용하지 않은 채로 둔다.
TEST(EditorAnimation_GraphCompileReportsAFailedApply) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, FixedId(RunId)));
    bench.previews.useError = ErrorCode::IoError;
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand));
    CHECK(bench.window.notices == 1 && bench.Applying().HasUnapplied());
    CHECK(bench.window.state == ui::NotificationCompletionState::Fail);
}

TEST(EditorAnimation_GraphCompileWithErrorsOpensMessages) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, AssetId{}));
    AnimationGraphApplying& applying = bench.Applying();
    CHECK(applying.Status() == AnimationGraphApplyStatus::Errors && applying.HasUnapplied());
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand) && bench.Frame());
    CHECK(bench.content.docks->IsActiveInGroup(AnimationGraphEditorMessagesTab));
    CHECK(bench.graphWindow->Messages()->VisibleCount() == bench.Checker().ErrorCount());
    CHECK(applying.HasUnapplied() && bench.window.notices == 0);

    // Find Results는 같은 묶음에 열린다.
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorFindCommand) && bench.Frame());
    CHECK(bench.content.docks->IsActiveInGroup(AnimationGraphEditorFindResultsTab));
    CHECK(!bench.content.docks->IsActiveInGroup(AnimationGraphEditorMessagesTab));
}

// 저장한 상태가 적용한 상태가 된다. 오류가 있는 채 저장하면 알린다.
TEST(EditorAnimation_GraphSaveApplies) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, FixedId(RunId)));
    REQUIRE(bench.Applying().HasUnapplied() && bench.Save() && bench.Frame());
    CHECK(!bench.Applying().HasUnapplied() && bench.window.notices == 0);
    REQUIRE(bench.SetClip(clip, AssetId{}) && bench.Save() && bench.Frame());
    CHECK(!bench.Applying().HasUnapplied() && bench.window.notices == 1);
    CHECK(bench.Applying().Status() == AnimationGraphApplyStatus::Errors);
    CHECK(bench.Frame() && bench.window.notices == 1);
}

TEST(EditorAnimation_GraphCloseAsksToApply) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{});
    Questions questions(bench.Applying());
    CloseReply reply;
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    CHECK(questions.count == 0 && reply.count == 1 && reply.last);

    REQUIRE(bench.SetClip(clip, FixedId(RunId)));
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    CHECK(questions.count == 1 && reply.count == 1);
    CHECK(questions.kind == AnimationGraphQuestionKind::ApplyBeforeClose);
    // 물음이 떠 있는 동안에는 다시 묻지도, 컴파일하지도 않는다.
    CHECK(bench.content.confirmClose.Execute(reply.Take()).Error() == ErrorCode::Busy);
    CHECK(!bench.content.commands->IsEnabled(AnimationGraphEditorCompileCommand));
    questions.Reply(ui::AppReturnType::Cancel);
    CHECK(reply.count == 2 && !reply.last && bench.Applying().HasUnapplied());

    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    questions.Reply(ui::AppReturnType::Yes);
    CHECK(reply.count == 3 && reply.last && !bench.Applying().HasUnapplied());
    CHECK(ShownClip(bench) == bench.assets.Asset(RunId));
}

// 버리면 적용한 상태로 돌아간다. 실행 취소 한 번으로 되살린다.
TEST(EditorAnimation_GraphCloseDiscards) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, FixedId(RunId)));
    Questions questions(bench.Applying());
    CloseReply reply;
    const usize undos = bench.editing.History().UndoCount();
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    questions.Reply(ui::AppReturnType::No);
    CHECK(reply.count == 1 && reply.last && !bench.Applying().HasUnapplied());
    CHECK(bench.editing.History().UndoCount() == undos + 1);
    CHECK(bench.Frame() && ShownClip(bench) == bench.assets.Asset(WalkId));
    REQUIRE(bench.Canvas().Model()->Undo().IsSuccess() && bench.Frame());
    CHECK(ShownClip(bench) == bench.assets.Asset(RunId) && bench.Applying().HasUnapplied());
}

// 오류가 있으면 적용할 수 없다. 버리고 닫을지만 묻는다.
TEST(EditorAnimation_GraphCloseWithErrors) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, AssetId{}));
    Questions questions(bench.Applying());
    CloseReply reply;
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    CHECK(questions.kind == AnimationGraphQuestionKind::DiscardErrors);
    questions.Reply(ui::AppReturnType::No);
    CHECK(reply.count == 1 && !reply.last && bench.Applying().HasUnapplied());
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    questions.Reply(ui::AppReturnType::Yes);
    CHECK(reply.count == 2 && reply.last && !bench.Applying().HasUnapplied());
}

// 적용하지 못하면 까닭을 보이고 닫지 않는다.
TEST(EditorAnimation_GraphCloseStaysOpenWhenApplyFails) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, FixedId(RunId)));
    Questions questions(bench.Applying());
    CloseReply reply;
    bench.previews.useError = ErrorCode::IoError;
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    questions.Reply(ui::AppReturnType::Yes);
    CHECK(questions.count == 2 && questions.kind == AnimationGraphQuestionKind::Failed);
    CHECK(reply.count == 0);
    questions.Reply(ui::AppReturnType::Ok);
    CHECK(reply.count == 1 && !reply.last && bench.Applying().HasUnapplied());
}

// 물음이 뜬 채 창을 놓으면 대화상자가 닫히고 답은 오지 않는다.
TEST(EditorAnimation_GraphReleaseClosesTheQuestion) {
    GraphEditorBench bench;
    const Guid clip = OpenSaved(bench);
    REQUIRE(clip != Guid{} && bench.SetClip(clip, FixedId(RunId)));
    CloseReply reply;
    REQUIRE(bench.content.confirmClose.Execute(reply.Take()));
    CHECK(bench.modals->isOpen);
    bench.content.release.Execute();
    CHECK(!bench.modals->isOpen && reply.count == 0);
    CHECK(!bench.content.hasUnapplied.Execute());
    CHECK(bench.content.confirmClose.Execute(reply.Take()).Error() == ErrorCode::NotReady);
    CHECK(reply.count == 0);
}

// 닫고 다시 열면 새로 붙잡는다. 미리 보기 에셋의 id는 같다.
TEST(EditorAnimation_GraphPreviewAssetIsStable) {
    GraphEditorBench bench;
    REQUIRE(OpenSaved(bench) != Guid{});
    const AssetId shown = bench.Applying().ShownAsset();
    bench.CloseContent();
    REQUIRE(bench.Open());
    CHECK(bench.Applying().HasPreview() && bench.Applying().ShownAsset() == shown);
    const uint32 writes = bench.PreviewWrites();
    // 붙잡을 때 쓴 사본에 이미 지금 내용이 들었다.
    CHECK(bench.Frame() && bench.PreviewWrites() == writes);
}

// 화면 갱신이 없는 실행에서도 창은 열리고 검사한다. 적용할 것은 없다.
TEST(EditorAnimation_GraphWindowWorksWithoutAppliedEdits) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    auto made = bench.Create(GraphPath, FixedId(SkeletonId));
    REQUIRE(made);
    bench.graphAsset = made.Value();
    AssetEditorArgs args = bench.GraphArgs();
    args.appliedEdits = nullptr;
    auto content = bench.extensions.MakeAssetEditor(ObjectTypeIdOf<AnimationGraph>(), args);
    REQUIRE(content);
    bench.content = Move(content.Value());
    bench.graphWindow = bench.registration.FindWindow(bench.content.docks.Get());
    REQUIRE(bench.graphWindow && bench.root->TryAddChild(bench.content.element) && bench.Frame());
    REQUIRE(bench.AddClip(WalkId) != Guid{});
    CHECK(bench.Checker().State() == AnimationGraphCheckState::Valid);
    CHECK(!bench.Applying().HasPreview() && !bench.Applying().HasUnapplied());
    CHECK(bench.Applying().ShownAsset() == bench.graphAsset);
    CHECK(bench.registration.Signatures().View(bench.registration.Nodes().Documents()).IsEmpty());
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorCompileCommand));
    CHECK(bench.Applying().Status() == AnimationGraphApplyStatus::Applied);
}

} // namespace animation_graph_applying_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
