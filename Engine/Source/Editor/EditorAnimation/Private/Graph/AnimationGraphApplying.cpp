#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphApplying.h"

#include "../EditorAnimationLog.h"
#include "AnimationGraphChecker.h"
#include "AnimationGraphSignatures.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <UiCore/Element.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace animation_graph_applying {

// 미리 보기 에셋의 id를 만드는 도메인이다. 그래프마다 늘 같아 창을 다시 열어도 쿠킹 결과가 쌓이지
// 않는다. 바꾸면 새로 쌓인다.
constexpr StringView PreviewIdDomain = "AnimationGraphEditor.Preview";
// 실행 취소 목록에 보이는 이름이다.
constexpr StringView DiscardTitle = "Discard Animation Graph Changes";
// 물음에 보이는 오류의 수다.
constexpr usize ShownErrors = 3;

constexpr TextLiteral AppliedText =
    Loc("AnimationGraphEditor.Compile.Applied",
        "Compile this graph. All changes are already used in levels and Tryout.");
constexpr TextLiteral UnappliedText =
    Loc("AnimationGraphEditor.Compile.Unapplied",
        "Compile this graph and use its changes in levels and Tryout.");
constexpr TextLiteral WarningsText =
    Loc("AnimationGraphEditor.Compile.Warnings",
        "Compile this graph. It has {Warnings, plural, one {# warning} other {# warnings}}. All "
        "changes are already used in levels and Tryout.");
constexpr TextLiteral ErrorsText =
    Loc("AnimationGraphEditor.Compile.Errors",
        "This graph has {Errors, plural, one {# error} other {# errors}}. Its changes cannot be "
        "used in levels and Tryout until they are fixed.");
constexpr TextLiteral UnknownText =
    Loc("AnimationGraphEditor.Compile.Unknown",
        "This graph could not be checked. Compile to check it again.");

constexpr TextLiteral CompileFailedText =
    Loc("AnimationGraphEditor.Compile.Failed", "The animation graph was not compiled");
constexpr TextLiteral SavedWithErrorsText =
    Loc("AnimationGraphEditor.Compile.SavedWithErrors",
        "Saved, but the graph cannot play until its errors are fixed");

constexpr TextLiteral ApplyBeforeCloseText =
    Loc("AnimationGraphEditor.Close.Apply",
        "Apply the changes to {Name} before closing?\nIf you choose No, the changes are lost.");
constexpr TextLiteral DiscardErrorsText =
    Loc("AnimationGraphEditor.Close.DiscardErrors",
        "The changes to {Name} have errors and cannot be applied.\n\n{Errors}\n\nDiscard the "
        "changes and close?\nTo keep them, choose No and save the graph.");
constexpr TextLiteral MoreErrorsText =
    Loc("AnimationGraphEditor.Close.MoreErrors",
        "{Errors}\n{Count, plural, one {# more error} other {# more errors}}",
        {.note = "Errors is the list of the first errors, one on each line."});
constexpr TextLiteral ApplyFailedText =
    Loc("AnimationGraphEditor.Close.ApplyFailed",
        "The changes could not be applied ({Error}). See the Output Log for details.");
constexpr TextLiteral NotCheckedText =
    Loc("AnimationGraphEditor.Close.NotChecked",
        "The changes could not be applied because the graph could not be checked ({Error}). See "
        "the Output Log for details.");
constexpr TextLiteral HasErrorsText =
    Loc("AnimationGraphEditor.Close.HasErrors",
        "The changes could not be applied because the graph now has errors.");
constexpr TextLiteral DiscardFailedText =
    Loc("AnimationGraphEditor.Close.DiscardFailed",
        "The changes could not be discarded ({Error}). See the Output Log for details.");

AssetId PreviewIdOf(AssetId graph) noexcept {
    return AssetId{DeriveGuid(PreviewIdDomain, graph.value, Guid{})};
}

Text ErrorNameOf(ErrorCode error) noexcept {
    return Text::FromValue(ErrorCodeName(error));
}

// 앞의 오류 몇 개를 줄마다 하나씩 쓰고, 남은 것이 있으면 그 수를 더한다.
Text ErrorListOf(const AnimationGraphChecker& checker, Allocator& allocator) noexcept {
    String joined(allocator);
    usize shown = 0;
    while (shown < checker.ErrorCount() && shown < ShownErrors) {
        const StringView line = checker.Diagnostics()[shown].message.View();
        if ((shown != 0 && !joined.TryAppend("\n")) || !joined.TryAppend(line)) {
            break;
        }

        ++shown;
    }

    // 빈 값은 Text 인자가 될 수 없다.
    Text list = joined.IsEmpty() ? Text(Invariant("-")) : Text::FromValue(joined.View());
    const uint64 left = checker.ErrorCount() - shown;
    return left == 0 ? Move(list)
                     : Text::Format(MoreErrorsText, {{"Errors", Move(list)}, {"Count", left}});
}

} // namespace animation_graph_applying

AnimationGraphApplying::AnimationGraphApplying(Allocator& allocator) noexcept
    : allocator_(allocator), question_(allocator) {
}

AnimationGraphApplying::~AnimationGraphApplying() noexcept {
    Stop();
}

Result<void> AnimationGraphApplying::Start(AnimationGraphApplyingArgs&& args) noexcept {
    if (args.packages == nullptr || args.nodes == nullptr || args.signatures == nullptr ||
        args.checker == nullptr || args.asset.IsNull() || args.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    started_ = true;
    seenSaves_ = SaveCount();
    if (args_.edits == nullptr) {
        return Result<void>::Success();
    }

    auto held =
        args_.edits->Hold(args_.asset, animation_graph_applying::PreviewIdOf(args_.asset), false);
    if (!held) {
        if (held.Error() != ErrorCode::NotReady) {
            Log::Error(LogEditorAnimation,
                       "The preview of the animation graph {Asset} could not be separated from the "
                       "level ({Error}); changes show in the level at once",
                       args_.asset, ErrorCodeName(held.Error()));
        }

        return Result<void>::Success();
    }

    hold_ = Move(held.Value());
    // 저장한 적 없는 그래프의 첫 미리 보기도 검사를 통과한 것만 쓴다.
    hold_.UpdateOnRequestOnly();
    ReadSignature();
    if (hold_.HasPreview() && (args_.checker->State() == AnimationGraphCheckState::Valid ||
                               args_.checker->State() == AnimationGraphCheckState::Warnings)) {
        // 붙잡으며 쓴 사본에 방금 컴파일한 프로그램이 들었다.
        shown_ = args_.checker->Content();
    }

    return Result<void>::Success();
}

void AnimationGraphApplying::Stop() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    isAsking_ = false;
    needsPreview_ = false;
    reply_ = {};
    question_.Cancel();
    if (hold_.IsActive()) {
        args_.signatures->Remove(args_.asset);
        hold_.Reset();
    }

    args_ = {};
}

uint64 AnimationGraphApplying::SaveCount() const noexcept {
    const EditorPackageInfo* const package = args_.packages->Find(args_.asset);
    return package != nullptr ? package->saves : 0;
}

void AnimationGraphApplying::ReadSignature() noexcept {
    if (args_.checker->IsClosed()) {
        // 세션과 함께 노드 등록부도 사라졌다. 옛 서명은 쓸 수 없다.
        args_.signatures->Remove(args_.asset);
        return;
    }

    if (auto read =
            args_.signatures->Read(*args_.packages, args_.asset, args_.object, *args_.nodes);
        !read) {
        Log::Warning(LogEditorAnimation,
                     "The applied inputs and parameters of the animation graph {Asset} could not "
                     "be read ({Error}); graphs that use it see its unapplied changes",
                     args_.asset, ErrorCodeName(read.Error()));
    }
}

void AnimationGraphApplying::Update() noexcept {
    if (!started_) {
        return;
    }

    NoticeSave();
    DecidePreview();
    UpdatePreview();
}

void AnimationGraphApplying::NoticeSave() noexcept {
    const uint64 saves = SaveCount();
    if (saves == seenSaves_) {
        return;
    }

    seenSaves_ = saves;
    if (hold_.IsActive()) {
        ReadSignature();
    }

    if (args_.checker->State() == AnimationGraphCheckState::Errors) {
        Notify(Text(animation_graph_applying::SavedWithErrorsText), Text());
    }
}

void AnimationGraphApplying::DecidePreview() noexcept {
    const AnimationGraphChecker& checker = *args_.checker;
    if (!hold_.IsActive() || checker.CheckCount() == seenCheck_) {
        return;
    }

    seenCheck_ = checker.CheckCount();
    // 오류가 있거나 검사하지 못한 문서는 보내지 않는다. 미리 보기는 앞의 그래프를 계속 재생한다.
    const bool isPlayable = checker.State() == AnimationGraphCheckState::Valid ||
                            checker.State() == AnimationGraphCheckState::Warnings;
    needsPreview_ = isPlayable && (!shown_ || !(*shown_ == checker.Content()));
}

bool AnimationGraphApplying::NeedsUpdate() const noexcept {
    return started_ && needsPreview_ && !args_.checker->IsClosed() &&
           !args_.checker->IsDragging() && hold_.WhyNoPreview() == UnshownEditsReason::None;
}

void AnimationGraphApplying::UpdatePreview() noexcept {
    // 창이 검사하지 않고 부르면 지금 문서는 검사한 것이 아닐 수 있다.
    if (!NeedsUpdate() || !args_.checker->IsCurrent()) {
        return;
    }

    // 다시 쓸지는 내용의 해시로 이미 정했다.
    auto updated = hold_.UpdatePreview(PreviewChange::Derived);
    if (!updated) {
        // 까닭은 서비스가 남겼다. 다음 검사까지 되풀이하지 않는다.
        needsPreview_ = false;
        return;
    }

    if (updated.Value()) {
        shown_ = args_.checker->Content();
        needsPreview_ = false;
    }
}

bool AnimationGraphApplying::CanCompile() const noexcept {
    return started_ && !isAsking_ && !args_.checker->IsClosed() && !args_.checker->IsDragging();
}

void AnimationGraphApplying::Compile() noexcept {
    using namespace animation_graph_applying;
    if (!CanCompile()) {
        return;
    }

    switch (args_.checker->CheckNow()) {
    case AnimationGraphCheckState::Errors:
        args_.showMessages.ExecuteIfBound();
        break;
    case AnimationGraphCheckState::Unknown:
        Notify(Text(CompileFailedText), ErrorNameOf(args_.checker->Error()));
        break;
    case AnimationGraphCheckState::Valid:
    case AnimationGraphCheckState::Warnings:
        if (Optional<Text> failure = Apply()) {
            Notify(Text(CompileFailedText), Move(*failure));
        }

        break;
    }
}

Optional<Text> AnimationGraphApplying::Apply() noexcept {
    if (!hold_.IsActive()) {
        // 고친 것이 이미 보인다.
        return {};
    }

    // 미리 보기는 Update가 내용을 견주어 맞춘다. 재생이 처음으로 돌아가지 않게 한다.
    if (auto applied = hold_.Apply(ApplyPreview::Keep); !applied) {
        return Text::Format(animation_graph_applying::ApplyFailedText,
                            {{"Error", animation_graph_applying::ErrorNameOf(applied.Error())}});
    }

    ReadSignature();
    return {};
}

void AnimationGraphApplying::Notify(Text&& text, Text&& detail) noexcept {
    if (args_.window == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Move(text);
    info.subText = Move(detail);
    info.defaultState = ui::NotificationCompletionState::Fail;
    args_.window->Notify(Move(info), true);
}

AnimationGraphApplyStatus AnimationGraphApplying::Status() const noexcept {
    if (!started_) {
        return AnimationGraphApplyStatus::Applied;
    }

    const AnimationGraphCheckState state = args_.checker->State();
    if (state == AnimationGraphCheckState::Errors) {
        return AnimationGraphApplyStatus::Errors;
    }

    if (state == AnimationGraphCheckState::Unknown) {
        return AnimationGraphApplyStatus::Unknown;
    }

    if (HasUnapplied()) {
        return AnimationGraphApplyStatus::Unapplied;
    }

    return state == AnimationGraphCheckState::Warnings ? AnimationGraphApplyStatus::Warnings
                                                       : AnimationGraphApplyStatus::Applied;
}

Text AnimationGraphApplying::StatusToolTip() const noexcept {
    using namespace animation_graph_applying;
    switch (Status()) {
    case AnimationGraphApplyStatus::Applied:
        break;
    case AnimationGraphApplyStatus::Unapplied:
        return Text(UnappliedText);
    case AnimationGraphApplyStatus::Warnings:
        return Text::Format(WarningsText,
                            {{"Warnings", static_cast<uint64>(args_.checker->WarningCount())}});
    case AnimationGraphApplyStatus::Errors:
        return Text::Format(ErrorsText,
                            {{"Errors", static_cast<uint64>(args_.checker->ErrorCount())}});
    case AnimationGraphApplyStatus::Unknown:
        return Text(UnknownText);
    }

    return Text(AppliedText);
}

AssetId AnimationGraphApplying::ShownAsset() const noexcept {
    return hold_.HasPreview() ? animation_graph_applying::PreviewIdOf(args_.asset) : args_.asset;
}

bool AnimationGraphApplying::IsPreviewUpdating() const noexcept {
    // 쓸 수 없는 에셋이면 needsPreview_가 남아 있어도 기다릴 것이 없다.
    return (needsPreview_ && hold_.WhyNoPreview() == UnshownEditsReason::None) ||
           hold_.IsUpdating();
}

void AnimationGraphApplying::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

Result<void> AnimationGraphApplying::AskBeforeClose(AssetEditorCloseReply&& reply) noexcept {
    using namespace animation_graph_applying;
    if (!started_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (isAsking_ || args_.checker->IsDragging()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!HasUnapplied()) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    // 이름은 물을 때 읽는다. 창을 연 뒤 이름을 바꿨을 수 있다.
    String name(allocator_);
    if (args_.readName.IsBound()) {
        if (auto named = args_.readName.Execute(name); !named) {
            return named;
        }
    }

    const Text shownName = Text::FromValue(name.View());
    const bool hasErrors = args_.checker->CheckNow() == AnimationGraphCheckState::Errors;
    Text message =
        hasErrors
            ? Text::Format(DiscardErrorsText, {{"Name", ui::BlankIfEmpty(shownName)},
                                               {"Errors", ErrorListOf(*args_.checker, allocator_)}})
            : Text::Format(ApplyBeforeCloseText, {{"Name", ui::BlankIfEmpty(shownName)}});
    // 답이 Ask 안에서 바로 올 수 있어 먼저 적는다.
    isAsking_ = true;
    reply_ = Move(reply);
    auto asked = Ask(hasErrors ? AnimationGraphQuestionKind::DiscardErrors
                               : AnimationGraphQuestionKind::ApplyBeforeClose,
                     Move(message));
    if (!asked) {
        isAsking_ = false;
        reply_ = {};
    }

    return asked;
}

Result<void> AnimationGraphApplying::Ask(AnimationGraphQuestionKind kind, Text&& message) noexcept {
    auto answered = AnimationGraphQuestion::Answer::CreateLambda(
        [weak = WeakFromThis(), kind](ui::AppReturnType answer) noexcept {
            if (const SharedPtr<AnimationGraphApplying> applying = weak.Lock()) {
                applying->Answer(kind, answer);
            }
        });
    if (hook_.IsBound()) {
        hook_.Execute(kind, message, Move(answered));
        return Result<void>::Success();
    }

    const SharedPtr<ui::Element> anchor = args_.anchor.Lock();
    if (!anchor) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return question_.Open(*anchor, args_.shaper, kind, Move(message), Move(answered));
}

void AnimationGraphApplying::Answer(AnimationGraphQuestionKind kind,
                                    ui::AppReturnType answer) noexcept {
    // Stop이 물음을 닫았으면 답할 곳이 없다.
    if (!started_ || !isAsking_) {
        return;
    }

    if (kind == AnimationGraphQuestionKind::ApplyBeforeClose) {
        if (answer == ui::AppReturnType::Yes) {
            ApplyAndClose();
        } else if (answer == ui::AppReturnType::No) {
            DiscardAndClose();
        } else {
            Finish(false);
        }

        return;
    }

    if (kind == AnimationGraphQuestionKind::DiscardErrors && answer == ui::AppReturnType::Yes) {
        DiscardAndClose();
        return;
    }

    Finish(false);
}

void AnimationGraphApplying::ApplyAndClose() noexcept {
    using namespace animation_graph_applying;
    // 물음이 떠 있는 동안 부르는 그래프가 적용됐을 수 있다.
    const AnimationGraphCheckState state = args_.checker->CheckNow();
    if (state == AnimationGraphCheckState::Errors) {
        Refuse(Text(HasErrorsText));
        return;
    }

    if (state == AnimationGraphCheckState::Unknown) {
        Refuse(Text::Format(NotCheckedText, {{"Error", ErrorNameOf(args_.checker->Error())}}));
        return;
    }

    if (Optional<Text> failure = Apply()) {
        Refuse(Move(*failure));
        return;
    }

    Finish(true);
}

void AnimationGraphApplying::DiscardAndClose() noexcept {
    using namespace animation_graph_applying;
    // 끝내기가 뒤에서 취소돼도 실행 취소로 되살릴 수 있다.
    if (auto reverted = hold_.Revert(DiscardTitle); !reverted) {
        Refuse(Text::Format(DiscardFailedText, {{"Error", ErrorNameOf(reverted.Error())}}));
        return;
    }

    Finish(true);
}

void AnimationGraphApplying::Refuse(Text&& message) noexcept {
    if (auto asked = Ask(AnimationGraphQuestionKind::Failed, Move(message)); !asked) {
        Log::Error(LogEditorAnimation,
                   "The editor of the animation graph {Asset} stays open, but the reason could not "
                   "be shown ({Error})",
                   args_.asset, ErrorCodeName(asked.Error()));
        Finish(false);
    }
}

void AnimationGraphApplying::Finish(bool accepted) noexcept {
    isAsking_ = false;
    const AssetEditorCloseReply reply = Move(reply_);
    reply_ = {};
    reply.ExecuteIfBound(accepted);
}

void ConnectAnimationGraphApplying(const SharedPtr<AnimationGraphApplying>& applying,
                                   AssetEditorContent& content) noexcept {
    const WeakPtr<AnimationGraphApplying> weak(applying);
    content.hasUnapplied = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<AnimationGraphApplying> locked = weak.Lock();
        return locked && locked->HasUnapplied();
    });
    content.confirmClose = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
        [weak](AssetEditorCloseReply&& reply) noexcept {
            const SharedPtr<AnimationGraphApplying> locked = weak.Lock();
            return locked ? locked->AskBeforeClose(Move(reply))
                          : Result<void>::Failure(ErrorCode::NotReady);
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
