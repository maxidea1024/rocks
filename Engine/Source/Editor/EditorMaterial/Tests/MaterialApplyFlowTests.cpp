#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorFramework/Tests/ShellAppliedEditsTestSupport.h"
#include "../Private/Apply/MaterialApplyFlow.h"
#include "../Private/Preview/MaterialEditorPreferences.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

// 머티리얼 창의 적용 흐름 시험이다(Docs/Design/MaterialEditor 12.4절): 적용·닫기·저장 앞의 물음과
// 그 답, Live Update. 에셋은 셸 서비스 시험의 것을 쓴다(흐름은 에셋 종류를 모른다).
namespace material_apply_flow_tests_file {

using namespace rocks;
using namespace rocks::shell_unsaved_edits_test;
using editor::AssetEditorCloseReply;
using editor::MaterialApplyErrors;
using editor::MaterialApplyFlow;
using editor::MaterialApplyQuestion;
using editor::MaterialApplyQuestionKind;
using editor::MaterialApplySubject;
using editor::MaterialEditorPreferences;
using editor::MaterialPreviewAssetId;

constexpr TextLiteral RefusedText = Invariant("The function calls itself.");

// 물음과 셸의 답을 적는 창 대신이다.
struct FlowBench {
    ~FlowBench() {
        if (flow) {
            flow->Stop();
        }
    }

    bool Prepare() noexcept {
        if (!scene.Prepare()) {
            return false;
        }

        saved = scene.Hero()->level;
        return Restart(true);
    }

    bool Restart(bool hasEdits, bool isEngineFallback = false) noexcept {
        if (flow) {
            flow->Stop();
        }

        Allocator& allocator = scene.rig.env.allocator;
        auto made = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        flow = Move(made.Value());
        flow->SetQuestionHook(MaterialApplyFlow::QuestionHook::CreateLambda(
            [this](MaterialApplyQuestionKind kind, const Text& message,
                   MaterialApplyQuestion::Answer&& reply) noexcept {
                ++questions;
                lastKind = kind;
                SourceTextContextProvider source;
                auto shown = ResolveText(message, source.Acquire());
                CHECK(shown && lastMessage.TryAssign(shown.Value().value.View()));
                answer = Move(reply);
            }));
        return flow
            ->Start({.edits = hasEdits ? scene.applied.Get() : nullptr,
                     .material = FixedId(HeroEditId),
                     .subject = subject,
                     .isEngineFallback = isEngineFallback,
                     .preferences = &preferences,
                     .readErrors = MaterialApplyFlow::ReadErrors::CreateLambda(
                         [this](MaterialApplyErrors& out) noexcept { return ReadErrors(out); }),
                     .readRefusal = Delegate<Result<Optional<Text>>()>::CreateLambda(
                         [this]() noexcept { return ReadRefusal(); }),
                     .readName = Delegate<Result<void>(String&)>::CreateLambda(
                         [](String& out) noexcept { return out.TryAssign("M_Hero"); })})
            .IsOk();
    }

    Result<void> ReadErrors(MaterialApplyErrors& out) noexcept {
        if (readError != ErrorCode::None) {
            return Result<void>::Failure(readError);
        }

        ++reads;
        out.instanceCount = instanceErrorCount;
        out.uncheckedInstances = uncheckedInstances;
        if (instanceErrorCount != 0) {
            String line(scene.rig.env.allocator);
            if (!line.TryAssign("MI_Hero: Multiply: Missing input B") ||
                !out.instanceLines.TryPushBack(Move(line))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        out.count = errorCount;
        for (usize at = 0; at < errorCount && at < editor::MaterialApplyErrorLines; ++at) {
            String line(scene.rig.env.allocator);
            if (!line.TryAssign("Multiply: Missing input A") ||
                !out.lines.TryPushBack(Move(line))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    Result<Optional<Text>> ReadRefusal() noexcept {
        using Out = Result<Optional<Text>>;
        if (refusalError != ErrorCode::None) {
            return Out::Failure(refusalError);
        }

        return Out::Success(isRefused ? Optional<Text>(Text(RefusedText)) : Optional<Text>());
    }

    // 열린 물음에 답한다(없으면 거짓).
    bool Answer(ui::AppReturnType value) noexcept {
        if (!answer.IsBound()) {
            return false;
        }

        MaterialApplyQuestion::Answer reply = Move(answer);
        answer = {};
        reply.Execute(value);
        return true;
    }

    AssetEditorCloseReply Reply() noexcept {
        return AssetEditorCloseReply::CreateLambda([this](bool accepted) noexcept {
            ++replies;
            isAccepted = accepted;
        });
    }

    bool Asks(MaterialApplyQuestionKind kind, StringView part) const noexcept {
        return answer.IsBound() && lastKind == kind && lastMessage.View().Contains(part);
    }

    AppliedScene scene;
    MaterialEditorPreferences preferences;
    SharedPtr<MaterialApplyFlow> flow;
    MaterialApplyQuestion::Answer answer;
    MaterialApplyQuestionKind lastKind = MaterialApplyQuestionKind::Refused;
    String lastMessage{scene.rig.env.allocator};
    int32 saved = 0;
    int32 questions = 0;
    int32 replies = 0;
    int32 reads = 0;
    usize errorCount = 0;
    usize instanceErrorCount = 0;
    usize uncheckedInstances = 0;
    ErrorCode readError = ErrorCode::None;
    ErrorCode refusalError = ErrorCode::None;
    bool isRefused = false;
    MaterialApplySubject subject = MaterialApplySubject::Material;
    bool isAccepted = false;
};

// 오류가 없으면 묻지 않고 적용한다. 바뀐 것이 없으면 아무 일도 없다.
TEST(MaterialApplyFlow_AppliesWithoutErrors) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    CHECK(bench.flow->ShownAsset() == MaterialPreviewAssetId(FixedId(HeroEditId)));
    CHECK(bench.flow->IsLive() && !bench.flow->HasUnapplied());
    bench.flow->Apply();
    CHECK(bench.scene.rig.host.useCalls == 0);

    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    CHECK(bench.flow->HasUnapplied());
    bench.flow->Apply();
    CHECK(bench.questions == 0 && !bench.flow->HasUnapplied());
    CHECK(bench.scene.rig.host.useCalls == 1);

    // 진단하지 못하면 묻지 않는다.
    REQUIRE(bench.scene.SetLevel(bench.saved + 2));
    bench.readError = ErrorCode::NotReady;
    bench.flow->Apply();
    CHECK(bench.questions == 0 && !bench.flow->HasUnapplied());
}

// 오류가 있으면 앞의 몇 개와 나머지 수를 보이고 묻는다. 다시 묻지 않기로 하면 다음부터 바로
// 적용하고, 다른 창에도 통한다.
TEST(MaterialApplyFlow_AsksAboutErrors) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.errorCount = editor::MaterialApplyErrorLines + 2;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "Multiply: Missing input A"));
    CHECK(bench.lastMessage.View().Contains("2 more errors"));
    // 묻는 동안 다시 눌러도 물음은 하나다.
    bench.flow->Apply();
    CHECK(bench.questions == 1);
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));
    CHECK(bench.flow->HasUnapplied() && bench.scene.rig.host.useCalls == 0);

    bench.errorCount = editor::MaterialApplyErrorLines + 1;
    bench.flow->Apply();
    CHECK(bench.lastMessage.View().Contains("1 more error"));
    CHECK(!bench.lastMessage.View().Contains("1 more errors"));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(!bench.flow->HasUnapplied() && bench.scene.rig.host.useCalls == 1);

    bench.errorCount = 1;
    REQUIRE(bench.scene.SetLevel(bench.saved + 2));
    bench.flow->Apply();
    CHECK(bench.questions == 3 && !bench.lastMessage.View().Contains("more error"));
    REQUIRE(bench.Answer(ui::AppReturnType::YesAll));
    CHECK(!bench.flow->HasUnapplied());
    REQUIRE(bench.scene.SetLevel(bench.saved + 3));
    REQUIRE(bench.Restart(true));
    REQUIRE(bench.scene.SetLevel(bench.saved + 4));
    bench.flow->Apply();
    CHECK(bench.questions == 3 && !bench.flow->HasUnapplied());
}

// 파생 인스턴스에만 오류가 있어도 묻는다. 보지 못한 수도 적는다. 머티리얼에도 오류가 있으면 함께
// 보인다. 다시 묻지 않기로 하면 읽지도 않는다.
TEST(MaterialApplyFlow_AsksAboutInstanceErrors) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.instanceErrorCount = 2;
    bench.uncheckedInstances = 3;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "Some instances of this"));
    CHECK(bench.lastMessage.View().Contains("MI_Hero: Multiply: Missing input B\n1 more error\n"
                                            "3 more instances were not checked."));
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));

    bench.errorCount = 1;
    bench.instanceErrorCount = 1;
    bench.uncheckedInstances = 1;
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "This material has errors"));
    CHECK(bench.lastMessage.View().Contains(
        "Multiply: Missing input A\nMI_Hero: Multiply: Missing input B\n"
        "1 more instance was not checked."));
    REQUIRE(bench.Answer(ui::AppReturnType::YesAll));
    const int32 reads = bench.reads;
    bench.flow->Apply();
    CHECK(bench.questions == 2 && bench.reads == reads && !bench.flow->HasUnapplied());
}

// 인스턴스의 오류만으로는 엔진이 대신 그리는 머티리얼을 막지 않는다. 묻기만 한다.
TEST(MaterialApplyFlow_AsksAboutInstancesOfTheFallbackMaterial) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.Restart(true, true));
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.instanceErrorCount = 1;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "Some instances of this"));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(!bench.flow->HasUnapplied());
}

// 사본에 쓰지 못한 노드는 보이지 않고 까닭을 알린다. 멈추기는 늘 된다.
TEST(MaterialApplyFlow_ReportsNodesItCannotShow) {
    constexpr Guid Node{0x4e, 1};
    FlowBench bench;
    REQUIRE(bench.Prepare());
    CHECK(bench.flow->SetViewedNode(Node) && bench.questions == 0);
    CHECK(bench.flow->SetViewedNode({}));
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.scene.rig.host.previewError = ErrorCode::IoError;
    CHECK(!bench.flow->SetViewedNode(Node));
    CHECK(bench.Asks(MaterialApplyQuestionKind::Refused, "could not be shown in the preview"));
    // 물음이 떠 있는 동안에는 하나 더 열지 않는다.
    CHECK(!bench.flow->SetViewedNode(Node) && bench.questions == 1);
    CHECK(bench.flow->SetViewedNode({}));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    bench.scene.rig.host.previewError = ErrorCode::None;
    CHECK(bench.flow->SetViewedNode(Node) && bench.questions == 1);
}

// 닫기: Cancel은 닫지 않고, No는 적용한 값으로 되돌리며(실행 취소 하나로 되살린다), Yes는 적용한다.
TEST(MaterialApplyFlow_AsksBeforeClose) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    CHECK(bench.replies == 1 && bench.isAccepted && bench.questions == 0);

    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyBeforeClose, "M_Hero"));
    CHECK(bench.flow->AskBeforeClose(bench.Reply()).Error() == ErrorCode::Busy);
    CHECK(bench.flow->AskBeforeSave(bench.Reply()).Error() == ErrorCode::Busy);
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));
    CHECK(bench.replies == 2 && !bench.isAccepted);
    CHECK(bench.scene.Hero()->level == bench.saved + 1);

    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::No));
    CHECK(bench.replies == 3 && bench.isAccepted);
    CHECK(bench.scene.Hero()->level == bench.saved && !bench.scene.Dirty());
    REQUIRE(bench.scene.editing->History().Undo());
    CHECK(bench.scene.Hero()->level == bench.saved + 1 && bench.flow->HasUnapplied());

    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.replies == 4 && bench.isAccepted && !bench.flow->HasUnapplied());
    CHECK(bench.scene.rig.host.useCalls == 1);
}

// 닫으며 적용할 때도 오류를 묻는다. 그만두면 닫지 않는다.
TEST(MaterialApplyFlow_CloseAsksAboutErrors) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.errorCount = 1;
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.replies == 0 && bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "Multiply"));
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));
    CHECK(bench.replies == 1 && !bench.isAccepted && bench.flow->HasUnapplied());

    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.replies == 2 && bench.isAccepted && !bench.flow->HasUnapplied());
}

// 적용하지 못하면 까닭을 알리고 닫지 않는다.
TEST(MaterialApplyFlow_ReportsFailedApply) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.scene.rig.host.useError = ErrorCode::IoError;
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.Asks(MaterialApplyQuestionKind::Refused, "IoError"));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.replies == 1 && !bench.isAccepted && bench.flow->HasUnapplied());
}

// 되돌리지 못하면 까닭을 보이고 닫지 않는다.
TEST(MaterialApplyFlow_ReportsFailedDiscard) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    {
        // 다른 편집이 진행 중이면 되돌릴 수 없다.
        TransactionScope busy(bench.scene.editing->History(), "Other Edit");
        REQUIRE(bench.Answer(ui::AppReturnType::No));
    }

    CHECK(bench.Asks(MaterialApplyQuestionKind::Refused, "Busy"));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.replies == 1 && !bench.isAccepted);
    CHECK(bench.flow->HasUnapplied() && bench.scene.Hero()->level == bench.saved + 1);
}

// 저장은 오류만 묻는다. 적용은 저장이 한다.
TEST(MaterialApplyFlow_AsksBeforeSave) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    CHECK(bench.replies == 1 && bench.isAccepted && bench.questions == 0);
    CHECK(bench.scene.rig.host.useCalls == 0 && bench.flow->HasUnapplied());

    bench.errorCount = 1;
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "Save it anyway?"));
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));
    CHECK(bench.replies == 2 && !bench.isAccepted);
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.replies == 3 && bench.isAccepted && bench.scene.rig.host.useCalls == 0);
}

// 엔진이 실패한 머티리얼 대신 그리는 머티리얼은 오류가 있으면 적용하지도 저장하지도 않는다.
TEST(MaterialApplyFlow_RefusesBrokenFallbackMaterial) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.Restart(true, true));
    bench.preferences.SkipErrorQuestion();
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.errorCount = 1;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::Refused, "Multiply"));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.flow->HasUnapplied());
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.replies == 1 && !bench.isAccepted);
    bench.errorCount = 0;
    bench.flow->Apply();
    CHECK(!bench.flow->HasUnapplied());
}

// 받을 수 없는 그래프는 오류보다 먼저 거절하고, 다시 묻지 않기로 했어도 적용하지 않는다.
TEST(MaterialApplyFlow_RefusesWhatCannotBeApplied) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.preferences.SkipErrorQuestion();
    bench.isRefused = true;
    bench.errorCount = 1;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::Refused, "calls itself"));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.flow->HasUnapplied() && bench.scene.rig.host.useCalls == 0);
    REQUIRE(bench.flow->AskBeforeSave(bench.Reply()));
    REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    CHECK(bench.replies == 1 && !bench.isAccepted);

    // 확인하지 못해도 적용하지 않는다.
    bench.isRefused = false;
    bench.refusalError = ErrorCode::NotReady;
    bench.flow->Apply();
    if (bench.answer.IsBound()) {
        REQUIRE(bench.Answer(ui::AppReturnType::Ok));
    }

    CHECK(bench.flow->HasUnapplied());
    bench.refusalError = ErrorCode::None;
    bench.errorCount = 0;
    bench.flow->Apply();
    CHECK(!bench.flow->HasUnapplied());
}

// 함수는 그대로 그릴 수 없으므로 미리보기 에셋이 없으면 보일 것이 없다. 물음도 함수라고 한다.
TEST(MaterialApplyFlow_Functions) {
    FlowBench bench;
    bench.subject = MaterialApplySubject::Function;
    REQUIRE(bench.Prepare());
    CHECK(bench.flow->ShownAsset() == MaterialPreviewAssetId(FixedId(HeroEditId)));
    CHECK(bench.flow->HasPreview() &&
          bench.flow->WhyNoPreview() == editor::UnshownEditsReason::None);
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.errorCount = 1;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors, "This material function has"));
    REQUIRE(bench.Answer(ui::AppReturnType::Cancel));
    REQUIRE(bench.Restart(false));
    CHECK(bench.flow->ShownAsset().IsNull() && !bench.flow->HasPreview());
}

// 함수 인스턴스는 Live Update 설정을 따르지 않고 늘 바로 보인다.
TEST(MaterialApplyFlow_FunctionInstances) {
    FlowBench bench;
    bench.subject = MaterialApplySubject::FunctionInstance;
    REQUIRE(bench.preferences.SetLivePreview(false));
    REQUIRE(bench.Prepare());
    CHECK(bench.flow->IsLive());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.errorCount = 1;
    bench.flow->Apply();
    CHECK(bench.Asks(MaterialApplyQuestionKind::ApplyWithErrors,
                     "This material function instance has"));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(!bench.flow->HasUnapplied());
    REQUIRE(bench.Restart(false));
    CHECK(bench.flow->ShownAsset().IsNull());
}

// Stop 뒤에는 늦은 답을 버리고 아무것도 하지 않는다.
TEST(MaterialApplyFlow_StopDropsTheAnswer) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    bench.flow->Stop();
    REQUIRE(bench.Answer(ui::AppReturnType::No));
    CHECK(bench.replies == 0 && bench.scene.Hero()->level == bench.saved + 1);
    CHECK(!bench.flow->IsStarted() && !bench.flow->HasUnapplied());
    CHECK(bench.flow->AskBeforeClose(bench.Reply()).Error() == ErrorCode::NotReady);
    bench.flow->Apply();
    bench.flow->SetLive(false);
    CHECK(bench.flow->IsLive() && bench.preferences.Values().livePreview);
    bench.flow->Stop();
}

// 끈 Live Update는 다음 창의 처음 값이 된다. 꺼도 적용할 수 있다.
TEST(MaterialApplyFlow_RemembersLiveUpdate) {
    FlowBench bench;
    REQUIRE(bench.Prepare());
    const uint32 copies = bench.scene.rig.host.previewCalls;
    bench.flow->SetLive(false);
    CHECK(!bench.flow->IsLive() && !bench.preferences.Values().livePreview);
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    bench.scene.Tick();
    CHECK(bench.scene.rig.host.previewCalls == copies && bench.flow->HasUnapplied());
    bench.flow->Apply();
    CHECK(!bench.flow->HasUnapplied());
    REQUIRE(bench.Restart(true));
    CHECK(!bench.flow->IsLive());
    REQUIRE(bench.scene.SetLevel(bench.saved + 2));
    const uint32 before = bench.scene.rig.host.previewCalls;
    bench.flow->SetLive(true);
    bench.scene.Tick();
    CHECK(bench.preferences.Values().livePreview);
    CHECK(bench.scene.rig.host.previewCalls == before + 1);
}

// 셸 밖에서는 머티리얼 자체를 보이고 적용할 것이 없다. 설정이 없으면 시작하지 않는다.
TEST(MaterialApplyFlow_WorksWithoutTheShellService) {
    FlowBench bench;
    REQUIRE(bench.Prepare() && bench.Restart(false));
    CHECK(bench.flow->ShownAsset() == FixedId(HeroEditId));
    REQUIRE(bench.scene.SetLevel(bench.saved + 1));
    CHECK(!bench.flow->HasUnapplied());
    bench.flow->Apply();
    CHECK(bench.scene.rig.host.useCalls == 0);
    REQUIRE(bench.flow->AskBeforeClose(bench.Reply()));
    CHECK(bench.replies == 1 && bench.isAccepted);

    Allocator& allocator = bench.scene.rig.env.allocator;
    auto made = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
    REQUIRE(made);
    CHECK(made.Value()->Start({.material = FixedId(HeroEditId)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!made.Value()->IsStarted());
}

} // namespace material_apply_flow_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
