#include "MaterialApplyQuestion.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ApplyQuestionTitleText = Loc("MaterialEditor.Apply.Title", "Material Editor");
constexpr TextLiteral ApplyQuestionContinueText = Loc("MaterialEditor.Apply.Continue", "Continue");
constexpr TextLiteral ApplyQuestionDoNotAskText =
    Loc("MaterialEditor.Apply.DoNotAskAgain", "Don't ask again until Rocks Strata restarts");
// 메시지 대화상자와 같은 줄바꿈 폭·높이·단추 폭이다(ToolElements MessageDialog).
constexpr float ApplyQuestionWrapWidth = 512.0f;
constexpr float ApplyQuestionMaxHeight = 550.0f;
constexpr float ApplyQuestionButtonWidth = 80.0f;

} // namespace

MaterialApplyQuestion::MaterialApplyQuestion(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MaterialApplyQuestion::~MaterialApplyQuestion() noexcept {
    Cancel();
}

bool MaterialApplyQuestion::IsOpen() const noexcept {
    return dialog_ && dialog_->IsOpen();
}

void MaterialApplyQuestion::Cancel() noexcept {
    answer_ = {};
    if (IsOpen()) {
        // 닫지 못한 까닭은 대화상자가 남긴다.
        (void)dialog_->Close();
    }

    dialog_.Reset();
    doNotAskAgain_.Reset();
}

Result<SharedPtr<ui::CheckBox>>
MaterialApplyQuestion::MakeDoNotAskAgain(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Out = Result<SharedPtr<ui::CheckBox>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!check) {
        return Out::Failure(check.Error());
    }

    auto label =
        ui::MakePlainLabel(allocator_, shaper, Text(ApplyQuestionDoNotAskText), ui::NormalFontSize);
    if (!label) {
        return Out::Failure(label.Error());
    }

    if (auto labelled = check.Value()->AddLabel(label.Value()); !labelled) {
        return Out::Failure(labelled.Error());
    }

    return Out::Success(Move(check.Value()));
}

Result<void> MaterialApplyQuestion::Open(const ui::Element& from,
                                         const SharedPtr<ui::TextShaper>& shaper,
                                         MaterialApplyQuestionKind kind, Text&& message,
                                         Answer&& answer) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label =
        ui::MakePlainLabel(allocator_, shaper, ui::BlankIfEmpty(message), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (auto wrapped =
            label.Value()->SetWrapping(ApplyQuestionWrapWidth, text::TextAlignment::Left);
        !wrapped) {
        return wrapped;
    }

    SharedPtr<ui::CheckBox> doNotAskAgain;
    if (kind == MaterialApplyQuestionKind::ApplyWithErrors) {
        auto made = MakeDoNotAskAgain(shaper);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        doNotAskAgain = Move(made.Value());
    }

    using ui::CustomDialogButtonRole;
    ui::CustomDialogButton closing[] = {
        {.text = ui::CommonText::Yes, .role = CustomDialogButtonRole::Confirm, .primary = true},
        {.text = ui::CommonText::No},
        {.text = ui::CommonText::Cancel, .role = CustomDialogButtonRole::Cancel}};
    ui::CustomDialogButton withErrors[] = {
        {.text = ApplyQuestionContinueText,
         .role = CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = ui::CommonText::Cancel, .role = CustomDialogButtonRole::Cancel}};
    ui::CustomDialogButton refused[] = {
        {.text = ui::CommonText::Ok, .role = CustomDialogButtonRole::Confirm, .primary = true}};
    Span<ui::CustomDialogButton> buttons(refused);
    if (kind == MaterialApplyQuestionKind::ApplyBeforeClose) {
        buttons = Span<ui::CustomDialogButton>(closing);
    } else if (kind == MaterialApplyQuestionKind::ApplyWithErrors) {
        buttons = Span<ui::CustomDialogButton>(withErrors);
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    const bool isRefused = kind == MaterialApplyQuestionKind::Refused;
    Result<void> opened = dialog.Value()->Initialize(
        {.title = Text(ApplyQuestionTitleText),
         .content = SharedPtr<ui::Element>(label.Value()),
         .buttons = buttons,
         .icon = ui::icons::Warning,
         .iconColor = isRefused ? ui::ThemeSlot::Error : ui::ThemeSlot::Warning,
         .iconSize = ui::icons::Icon24,
         .iconAlignment = ui::StackAlignment::Start,
         .beforeButtons = SharedPtr<ui::Element>(doNotAskAgain),
         .paddingKeys = {.root = &ui::MessageDialogPaddingMetric,
                         .buttonArea = &ui::MessageDialogButtonAreaPaddingMetric,
                         .contentArea = &ui::MessageDialogContentAreaPaddingMetric},
         .scrollBoxMaxHeight = ApplyQuestionMaxHeight,
         .minButtonWidth = ApplyQuestionButtonWidth,
         .uniformButtons = true});
    if (opened) {
        opened =
            dialog.Value()->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(
                                           [this](int32 pressed) noexcept { Close(pressed); }));
    }

    if (!opened) {
        return opened;
    }

    kind_ = kind;
    answer_ = Move(answer);
    dialog_ = Move(dialog.Value());
    doNotAskAgain_ = Move(doNotAskAgain);
    return Result<void>::Success();
}

void MaterialApplyQuestion::Close(int32 pressed) noexcept {
    const bool isRemembered =
        doNotAskAgain_ && doNotAskAgain_->GetState() == ui::CheckState::Checked;
    ui::AppReturnType value = ui::AppReturnType::Cancel;
    // 첫 단추는 Yes·Continue, 닫기 물음의 둘째는 No다.
    if (pressed == 0 && kind_ != MaterialApplyQuestionKind::Refused) {
        value = isRemembered ? ui::AppReturnType::YesAll : ui::AppReturnType::Yes;
    } else if (pressed == 1 && kind_ == MaterialApplyQuestionKind::ApplyBeforeClose) {
        value = ui::AppReturnType::No;
    }

    // 답이 다음 물음을 열 수 있으므로 비운 뒤 부른다.
    Answer answer = Move(answer_);
    answer_ = {};
    dialog_.Reset();
    doNotAskAgain_.Reset();
    answer.ExecuteIfBound(value);
}

} // namespace rocks::editor
