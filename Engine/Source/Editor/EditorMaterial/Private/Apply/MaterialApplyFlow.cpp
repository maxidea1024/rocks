#include "MaterialApplyFlow.h"

#include "../EditorMaterialLog.h"
#include "../Preview/MaterialEditorPreferences.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// 미리보기 에셋 id를 만드는 도메인이다. 바꾸면 쿠킹 결과가 새로 쌓인다.
constexpr StringView MaterialPreviewIdDomain = "MaterialEditor.Preview";
// 실행 취소 목록에 보이는 이름이다.
constexpr StringView MaterialDiscardTitle = "Discard Material Changes";
constexpr StringView FunctionDiscardTitle = "Discard Material Function Changes";
constexpr StringView FunctionInstanceDiscardTitle = "Discard Material Function Instance Changes";

constexpr TextLiteral ApplyBeforeCloseText =
    Loc("MaterialEditor.Apply.BeforeClose",
        "Apply the changes to {Name} before closing?\nIf you choose No, the changes are lost.");
constexpr TextLiteral ApplyWithErrorsText =
    Loc("MaterialEditor.Apply.WithErrors",
        "This material has errors and may not render correctly.\n\n{Errors}\n\nApply the changes "
        "anyway?");
constexpr TextLiteral SaveWithErrorsText =
    Loc("MaterialEditor.Apply.SaveWithErrors",
        "This material has errors and may not render correctly.\n\n{Errors}\n\nSave it anyway?");
constexpr TextLiteral ApplyFunctionWithErrorsText =
    Loc("MaterialEditor.Apply.FunctionWithErrors",
        "This material function has errors. Materials that use it may not render "
        "correctly.\n\n{Errors}\n\nApply the changes anyway?");
constexpr TextLiteral SaveFunctionWithErrorsText =
    Loc("MaterialEditor.Apply.SaveFunctionWithErrors",
        "This material function has errors. Materials that use it may not render "
        "correctly.\n\n{Errors}\n\nSave it anyway?");
constexpr TextLiteral ApplyFunctionInstanceWithErrorsText =
    Loc("MaterialEditor.Apply.FunctionInstanceWithErrors",
        "This material function instance has errors. Materials that use it may not render "
        "correctly.\n\n{Errors}\n\nApply the changes anyway?");
constexpr TextLiteral SaveFunctionInstanceWithErrorsText =
    Loc("MaterialEditor.Apply.SaveFunctionInstanceWithErrors",
        "This material function instance has errors. Materials that use it may not render "
        "correctly.\n\n{Errors}\n\nSave it anyway?");
constexpr TextLiteral ApplyWithInstanceErrorsText =
    Loc("MaterialEditor.Apply.WithInstanceErrors",
        "Some instances of this material have errors and may not render "
        "correctly.\n\n{Errors}\n\nApply the changes anyway?");
constexpr TextLiteral SaveWithInstanceErrorsText =
    Loc("MaterialEditor.Apply.SaveWithInstanceErrors",
        "Some instances of this material have errors and may not render "
        "correctly.\n\n{Errors}\n\nSave it anyway?");
constexpr TextLiteral ApplyUncheckedInstancesText =
    Loc("MaterialEditor.Apply.UncheckedInstances",
        "{Errors}\n{Count, plural, one {# more instance was not checked.} other {# more instances "
        "were not checked.}}",
        {.note = "Errors is the list of the errors found, one on each line."});
constexpr TextLiteral ApplyMoreErrorsText =
    Loc("MaterialEditor.Apply.MoreErrors",
        "{Errors}\n{Count, plural, one {# more error} other {# more errors}}",
        {.note = "Errors is the list of the first errors, one on each line."});
constexpr TextLiteral ApplyDefaultMaterialText =
    Loc("MaterialEditor.Apply.DefaultMaterial",
        "The changes cannot be applied or saved. The engine draws this material in place of "
        "materials that fail, so it must not have errors.\n\n{Errors}");
constexpr TextLiteral ApplyFailedText =
    Loc("MaterialEditor.Apply.Failed",
        "The changes could not be applied ({Error}). See the Output Log for details.");
constexpr TextLiteral ViewNodeFailedText =
    Loc("MaterialEditor.Apply.ViewNodeFailed",
        "This node could not be shown in the preview ({Error}). See the Output Log for details.");
constexpr TextLiteral DiscardFailedText =
    Loc("MaterialEditor.Apply.DiscardFailed",
        "The changes could not be discarded ({Error}). See the Output Log for details.");

// subject마다 다른 글이다.
struct ApplySubjectTexts {
    StringView discardTitle;
    TextLiteral applyWithErrors;
    TextLiteral saveWithErrors;
};

const ApplySubjectTexts& TextsOf(MaterialApplySubject subject) noexcept {
    static constexpr ApplySubjectTexts MaterialTexts{MaterialDiscardTitle, ApplyWithErrorsText,
                                                     SaveWithErrorsText};
    static constexpr ApplySubjectTexts FunctionTexts{
        FunctionDiscardTitle, ApplyFunctionWithErrorsText, SaveFunctionWithErrorsText};
    static constexpr ApplySubjectTexts FunctionInstanceTexts{FunctionInstanceDiscardTitle,
                                                             ApplyFunctionInstanceWithErrorsText,
                                                             SaveFunctionInstanceWithErrorsText};
    switch (subject) {
    case MaterialApplySubject::Function:
        return FunctionTexts;
    case MaterialApplySubject::FunctionInstance:
        return FunctionInstanceTexts;
    case MaterialApplySubject::Material:
        break;
    }

    return MaterialTexts;
}

// 오류 count개 가운데 앞의 줄들이다. 다 보이지 못하면 나머지 수를 더한다.
Text ErrorLinesText(Span<const String> lines, usize count, Allocator& allocator) noexcept {
    String joined(allocator);
    usize shown = 0;
    for (const String& line : lines) {
        const bool added = (shown == 0 || joined.TryAppend("\n")) && joined.TryAppend(line.View());
        if (!added) {
            break;
        }

        ++shown;
    }

    // 빈 값은 Text 인자가 될 수 없다.
    Text list = joined.IsEmpty() ? Text(Invariant("-")) : Text::FromValue(joined.View());
    if (shown == count) {
        return list;
    }

    return Text::Format(ApplyMoreErrorsText,
                        {{"Errors", Move(list)}, {"Count", static_cast<uint64>(count - shown)}});
}

// 머티리얼의 오류가 먼저이고 인스턴스의 오류가 뒤다. 보지 못한 인스턴스가 있으면 그 수를 더한다.
Text ErrorListText(const MaterialApplyErrors& errors, Allocator& allocator) noexcept {
    const Text instances =
        ErrorLinesText(errors.instanceLines.View(), errors.instanceCount, allocator);
    Text list = errors.count == 0 ? instances.Clone()
                                  : ErrorLinesText(errors.lines.View(), errors.count, allocator);
    if (errors.count != 0 && errors.instanceCount != 0) {
        list = Text::Format(Invariant("{Errors}\n{Instances}"),
                            {{"Errors", Move(list)}, {"Instances", instances.Clone()}});
    }

    return errors.uncheckedInstances == 0
               ? Move(list)
               : Text::Format(ApplyUncheckedInstancesText,
                              {{"Errors", Move(list)},
                               {"Count", static_cast<uint64>(errors.uncheckedInstances)}});
}

} // namespace

AssetId MaterialPreviewAssetId(AssetId material) noexcept {
    return AssetId{DeriveGuid(MaterialPreviewIdDomain, material.value, Guid{})};
}

MaterialApplyFlow::MaterialApplyFlow(Allocator& allocator) noexcept
    : allocator_(allocator), question_(allocator) {
}

MaterialApplyFlow::~MaterialApplyFlow() noexcept {
    Stop();
}

Result<void> MaterialApplyFlow::Start(Args&& args) noexcept {
    if (started_ || args.preferences == nullptr) {
        return Result<void>::Failure(started_ ? ErrorCode::AlreadyExists
                                              : ErrorCode::InvalidArgument);
    }

    material_ = args.material;
    subject_ = args.subject;
    isEngineFallback_ = args.isEngineFallback;
    preferences_ = args.preferences;
    shaper_ = Move(args.shaper);
    anchor_ = Move(args.anchor);
    readErrors_ = Move(args.readErrors);
    readRefusal_ = Move(args.readRefusal);
    readName_ = Move(args.readName);
    isLive_ =
        subject_ == MaterialApplySubject::FunctionInstance || preferences_->Values().livePreview;
    started_ = true;
    if (args.edits == nullptr) {
        return Result<void>::Success();
    }

    auto held = args.edits->Hold(material_, MaterialPreviewAssetId(material_), isLive_,
                                 Move(args.writer), Move(args.base));
    if (held) {
        hold_ = Move(held.Value());
    } else if (held.Error() != ErrorCode::NotReady) {
        Log::Error(LogEditorMaterial,
                   "The preview of the material {Asset} could not be separated from the level "
                   "({Error}); changes show in the level at once",
                   material_, ErrorCodeName(held.Error()));
    }

    return Result<void>::Success();
}

void MaterialApplyFlow::Stop() noexcept {
    started_ = false;
    purpose_ = Purpose::None;
    reply_ = {};
    question_.Cancel();
    hold_.Reset();
    readErrors_ = {};
    readName_ = {};
    readRefusal_ = {};
    preferences_ = nullptr;
}

AssetId MaterialApplyFlow::ShownAsset() const noexcept {
    if (hold_.HasPreview()) {
        return MaterialPreviewAssetId(material_);
    }

    return subject_ == MaterialApplySubject::Material ? material_ : AssetId{};
}

bool MaterialApplyFlow::HasUnapplied() const noexcept {
    return hold_.HasUnapplied();
}

void MaterialApplyFlow::SetLive(bool live) noexcept {
    if (!started_ || live == isLive_) {
        return;
    }

    isLive_ = live;
    hold_.SetLive(live);
    // 저장하지 못한 까닭은 preferences가 남긴다. 이 창의 값은 바뀐다.
    (void)preferences_->SetLivePreview(live);
}

void MaterialApplyFlow::SetShownOn(AssetId mesh) noexcept {
    use_.shownOn = mesh;
    // 못 넘긴 메시는 다음 사본이 넘긴다(까닭은 셸이 남긴다).
    (void)hold_.SetUse(use_);
}

bool MaterialApplyFlow::SetViewedNode(Guid node) noexcept {
    AssetCopyUse use = use_;
    use.previewNode = node;
    const Result<void> set = hold_.SetUse(use);
    if (set || node == Guid{}) {
        use_ = use;
        return true;
    }

    // 다른 물음이 떠 있으면 로그만 남는다.
    if (purpose_ == Purpose::None) {
        purpose_ = Purpose::Notice;
        Refuse(Text::Format(ViewNodeFailedText,
                            {{"Error", Text::FromValue(ErrorCodeName(set.Error()))}}));
    }

    return false;
}

void MaterialApplyFlow::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

void MaterialApplyFlow::Apply() noexcept {
    if (!started_ || purpose_ != Purpose::None || !HasUnapplied()) {
        return;
    }

    purpose_ = Purpose::Apply;
    CheckErrorsOrFinish();
}

Result<void> MaterialApplyFlow::AskBeforeClose(AssetEditorCloseReply&& reply) noexcept {
    if (!started_ || purpose_ != Purpose::None) {
        return Result<void>::Failure(started_ ? ErrorCode::Busy : ErrorCode::NotReady);
    }

    if (!HasUnapplied()) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    // 이름은 물을 때 읽는다(창을 연 뒤 이름을 바꿨을 수 있다).
    String name(allocator_);
    if (readName_.IsBound()) {
        if (auto named = readName_.Execute(name); !named) {
            return named;
        }
    }

    purpose_ = Purpose::Close;
    reply_ = Move(reply);
    const Text shownName = Text::FromValue(name.View());
    auto asked = Ask(MaterialApplyQuestionKind::ApplyBeforeClose,
                     Text::Format(ApplyBeforeCloseText, {{"Name", ui::BlankIfEmpty(shownName)}}));
    if (!asked) {
        purpose_ = Purpose::None;
        reply_ = {};
    }

    return asked;
}

Result<void> MaterialApplyFlow::AskBeforeSave(AssetEditorCloseReply&& reply) noexcept {
    if (!started_ || purpose_ != Purpose::None) {
        return Result<void>::Failure(started_ ? ErrorCode::Busy : ErrorCode::NotReady);
    }

    if (!HasUnapplied()) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    purpose_ = Purpose::Save;
    reply_ = Move(reply);
    auto checked = CheckErrors();
    if (!checked) {
        purpose_ = Purpose::None;
        reply_ = {};
    }

    return checked;
}

Result<void> MaterialApplyFlow::Ask(MaterialApplyQuestionKind kind, Text&& message) noexcept {
    auto answered = MaterialApplyQuestion::Answer::CreateLambda(
        [weak = WeakFromThis(), kind](ui::AppReturnType answer) noexcept {
            if (const SharedPtr<MaterialApplyFlow> flow = weak.Lock()) {
                flow->Answer(kind, answer);
            }
        });
    if (hook_.IsBound()) {
        hook_.Execute(kind, message, Move(answered));
        return Result<void>::Success();
    }

    const SharedPtr<ui::Element> anchor = anchor_.Lock();
    if (!anchor) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return question_.Open(*anchor, shaper_, kind, Move(message), Move(answered));
}

void MaterialApplyFlow::Answer(MaterialApplyQuestionKind kind, ui::AppReturnType answer) noexcept {
    // Stop이 물음을 닫았으면 답할 곳이 없다.
    if (!started_ || purpose_ == Purpose::None) {
        return;
    }

    switch (kind) {
    case MaterialApplyQuestionKind::ApplyBeforeClose:
        AnswerClose(answer);
        break;
    case MaterialApplyQuestionKind::ApplyWithErrors:
        if (answer == ui::AppReturnType::YesAll) {
            preferences_->SkipErrorQuestion();
        }

        Continue(answer == ui::AppReturnType::Yes || answer == ui::AppReturnType::YesAll);
        break;
    case MaterialApplyQuestionKind::Refused:
        Finish(false);
        break;
    }
}

void MaterialApplyFlow::AnswerClose(ui::AppReturnType answer) noexcept {
    if (answer == ui::AppReturnType::Yes) {
        CheckErrorsOrFinish();
        return;
    }

    if (answer != ui::AppReturnType::No) {
        Finish(false);
        return;
    }

    // 끝내기가 뒤에서 취소돼도 실행 취소로 되살릴 수 있다.
    if (auto reverted = hold_.Revert(TextsOf(subject_).discardTitle); !reverted) {
        Refuse(Text::Format(DiscardFailedText,
                            {{"Error", Text::FromValue(ErrorCodeName(reverted.Error()))}}));
        return;
    }

    Finish(true);
}

Result<void> MaterialApplyFlow::CheckErrors() noexcept {
    if (readRefusal_.IsBound()) {
        auto refusal = readRefusal_.Execute();
        if (!refusal) {
            return Result<void>::Failure(refusal.Error());
        }

        if (refusal.Value()) {
            return Ask(MaterialApplyQuestionKind::Refused, Move(*refusal.Value()));
        }
    }

    // 물을 것이 없으면 인스턴스까지 번역해 보지 않는다.
    if (!isEngineFallback_ && preferences_->SkipsErrorQuestion()) {
        Continue(true);
        return Result<void>::Success();
    }

    MaterialApplyErrors errors(allocator_);
    const bool read = readErrors_.IsBound() && readErrors_.Execute(errors).IsOk();
    if (!read || (errors.count == 0 && errors.instanceCount == 0)) {
        Continue(true);
        return Result<void>::Success();
    }

    // 인스턴스의 오류는 엔진이 대신 그리는 머티리얼을 망가뜨리지 않는다.
    if (isEngineFallback_ && errors.count != 0) {
        return Ask(MaterialApplyQuestionKind::Refused,
                   Text::Format(ApplyDefaultMaterialText,
                                {{"Errors", ErrorListText(errors, allocator_)}}));
    }

    if (preferences_->SkipsErrorQuestion()) {
        Continue(true);
        return Result<void>::Success();
    }

    const ApplySubjectTexts& texts = TextsOf(subject_);
    const bool isSaving = purpose_ == Purpose::Save;
    const Text question =
        errors.count != 0
            ? Text(isSaving ? texts.saveWithErrors : texts.applyWithErrors)
            : Text(isSaving ? SaveWithInstanceErrorsText : ApplyWithInstanceErrorsText);
    return Ask(MaterialApplyQuestionKind::ApplyWithErrors,
               Text::Format(question, {{"Errors", ErrorListText(errors, allocator_)}}));
}

void MaterialApplyFlow::CheckErrorsOrFinish() noexcept {
    if (auto checked = CheckErrors(); !checked) {
        Log::Error(LogEditorMaterial,
                   "The question about the errors of the material {Asset} could not be shown "
                   "({Error}); the changes are not applied",
                   material_, ErrorCodeName(checked.Error()));
        Finish(false);
    }
}

void MaterialApplyFlow::Continue(bool accepted) noexcept {
    // 저장은 그 자체로 적용이다.
    if (!accepted || purpose_ == Purpose::Save) {
        Finish(accepted);
        return;
    }

    if (auto applied = hold_.Apply(); !applied) {
        Refuse(Text::Format(ApplyFailedText,
                            {{"Error", Text::FromValue(ErrorCodeName(applied.Error()))}}));
        return;
    }

    Finish(true);
}

void MaterialApplyFlow::Refuse(Text&& message) noexcept {
    // 까닭은 이미 로그에 있다.
    if (!Ask(MaterialApplyQuestionKind::Refused, Move(message))) {
        Finish(false);
    }
}

void ConnectApplying(const SharedPtr<MaterialApplyFlow>& flow,
                     AssetEditorContent& content) noexcept {
    const WeakPtr<MaterialApplyFlow> weak(flow);
    content.hasUnapplied = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MaterialApplyFlow> locked = weak.Lock();
        return locked && locked->HasUnapplied();
    });
    content.confirmClose = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
        [weak](AssetEditorCloseReply&& reply) noexcept {
            const SharedPtr<MaterialApplyFlow> locked = weak.Lock();
            return locked ? locked->AskBeforeClose(Move(reply))
                          : Result<void>::Failure(ErrorCode::NotReady);
        });
    content.confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
        [weak](AssetEditorCloseReply&& reply) noexcept {
            const SharedPtr<MaterialApplyFlow> locked = weak.Lock();
            return locked ? locked->AskBeforeSave(Move(reply))
                          : Result<void>::Failure(ErrorCode::NotReady);
        });
}

void MaterialApplyFlow::Finish(bool accepted) noexcept {
    purpose_ = Purpose::None;
    AssetEditorCloseReply reply = Move(reply_);
    reply_ = {};
    reply.ExecuteIfBound(accepted);
}

} // namespace rocks::editor
