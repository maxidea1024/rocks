#include <ToolElements/Dialogs/MessageDialog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMessageDialog{"ToolElements.MessageDialog"};
// 제목을 주지 않은 대화상자의 제목이다(UE FMessageDialog 기본 제목).
constexpr TextLiteral DefaultMessageTitle = Loc("ToolElements.MessageDialog.Title", "Message");
// 배치 값이다(UE SChoiceDialog::Construct — 여백·간격은 테마 키 "MessageDialog.*", Docs/Design/
// UiToolkit 42.7절 UWS3a1).
constexpr float MessageMaxHeight = 550.0f;
// 단추 최소 폭이다(UE StandardDialog.MinDesiredSlotWidth).
constexpr float MessageMinButtonWidth = 80.0f;
// 복사 단추 아이콘이다(UE Icons.Clipboard 16).
constexpr Vec2 CopyIconSize = icons::Icon16;
// 한 형식의 단추 수 상한이다(UE SChoiceDialog switch — 가장 긴 것이 셋).
constexpr usize MaxMessageButtons = 3;

struct MessageButtonSet {
    AppReturnType values[MaxMessageButtons]{};
    usize count = 0;
};

// 형식별 단추다(UE SChoiceDialog switch — 순서 그대로).
MessageButtonSet ButtonsFor(AppMessageType type) noexcept {
    using enum AppReturnType;
    switch (type) {
    case AppMessageType::Ok:
        return {{Ok}, 1};
    case AppMessageType::YesNo:
    case AppMessageType::YesNoYesAllNoAll:
        return {{Yes, No}, 2};
    case AppMessageType::OkCancel:
        return {{Ok, Cancel}, 2};
    case AppMessageType::YesNoCancel:
    case AppMessageType::YesNoYesAllNoAllCancel:
        return {{Yes, No, Cancel}, 3};
    case AppMessageType::CancelRetryContinue:
        return {{Continue, Retry, Cancel}, 3};
    case AppMessageType::YesNoYesAll:
        return {{Yes, No, YesAll}, 3};
    }

    return {};
}

bool HasApplyToAll(AppMessageType type) noexcept {
    return type == AppMessageType::YesNoYesAllNoAll ||
           type == AppMessageType::YesNoYesAllNoAllCancel;
}

// 단추 글자다(UE FDialogButtonTexts).
Text ButtonText(AppReturnType value) noexcept {
    switch (value) {
    case AppReturnType::No:
        return ui::CommonText::No;
    case AppReturnType::Yes:
        return ui::CommonText::Yes;
    case AppReturnType::YesAll:
        return Loc("ToolElements.Dialog.YesAll", "Yes All");
    case AppReturnType::NoAll:
        return Loc("ToolElements.Dialog.NoAll", "No All");
    case AppReturnType::Cancel:
        return ui::CommonText::Cancel;
    case AppReturnType::Ok:
        return ui::CommonText::Ok;
    case AppReturnType::Retry:
        return Loc("ToolElements.Dialog.Retry", "Retry");
    case AppReturnType::Continue:
        return Loc("ToolElements.Dialog.Continue", "Continue");
    }

    return Text{};
}

// 범주 아이콘이다(UE FDialogUtils::GetMessageCategoryIcon — *WithColor.Large).
struct CategoryIcon {
    VectorImageKey image{};
    ThemeSlot color = ThemeSlot::Foreground;
};

Optional<CategoryIcon> IconFor(AppMessageCategory category) noexcept {
    switch (category) {
    case AppMessageCategory::Warning:
        return CategoryIcon{icons::Warning, ThemeSlot::Warning};
    case AppMessageCategory::Error:
        return CategoryIcon{icons::Warning, ThemeSlot::Error};
    case AppMessageCategory::Success:
        return CategoryIcon{icons::Success, ThemeSlot::Success};
    case AppMessageCategory::Info:
        return CategoryIcon{icons::Info, ThemeSlot::Foreground};
    }

    return {};
}

} // namespace

MessageDialog::MessageDialog(Allocator& allocator, SharedPtr<TextShaper> shaper,
                             Platform platform) noexcept
    : CustomDialog(allocator, shaper), allocator_(allocator), shaper_(Move(shaper)),
      platform_(platform), values_(allocator) {
}

MessageDialog::~MessageDialog() noexcept = default;

Result<void> MessageDialog::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const MessageButtonSet set = ButtonsFor(args.type);
    const Optional<CategoryIcon> icon = IconFor(args.category);
    if (!shaper_ || set.count == 0 || !icon || !math::IsFinite(args.wrapMessageAt) ||
        args.wrapMessageAt < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 본문은 묶인 레이블이다(언어가 바뀌면 다시 푼다 — Docs/Design/Localization 9.2b절 LZ2b4a).
    message_ = args.message.IsEmpty() ? Text() : args.message.Clone();
    auto label = MakePlainLabel(allocator_, shaper_, BlankIfEmpty(message_), NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (auto wrapped = label.Value()->SetWrapping(args.wrapMessageAt, text::TextAlignment::Left);
        !wrapped) {
        return wrapped;
    }

    auto before = BuildBeforeButtons(args.type);
    if (!before || !values_.TryReserve(set.count)) {
        return Result<void>::Failure(before ? ErrorCode::OutOfMemory : before.Error());
    }

    CustomDialogButton buttons[MaxMessageButtons];
    for (usize i = 0; i < set.count; ++i) {
        const AppReturnType value = set.values[i];
        buttons[i].text = ButtonText(value);
        // 첫 단추가 기본 단추다(UE SChoiceDialog — 첫 슬롯에 초점·PrimaryButton).
        buttons[i].primary = i == 0;
        buttons[i].role = i == 0                           ? CustomDialogButtonRole::Confirm
                          : value == AppReturnType::Cancel ? CustomDialogButtonRole::Cancel
                                                           : CustomDialogButtonRole::Custom;
        (void)values_.TryPushBack(value);
    }

    auto built = CustomDialog::Initialize(
        {.title = args.title.IsEmpty() ? Text(DefaultMessageTitle) : Move(args.title),
         .content = label.Value(),
         .buttons = Span<CustomDialogButton>(buttons, set.count),
         .icon = icon.Value().image,
         .iconColor = icon.Value().color,
         .iconSize = icons::Icon24,
         .iconAlignment = StackAlignment::Start,
         .beforeButtons = before.Value(),
         .paddingKeys = {.root = &MessageDialogPaddingMetric,
                         .buttonArea = &MessageDialogButtonAreaPaddingMetric,
                         .contentArea = &MessageDialogContentAreaPaddingMetric},
         .scrollBoxMaxHeight = MessageMaxHeight,
         .minButtonWidth = MessageMinButtonWidth,
         .uniformButtons = true});
    if (!built) {
        values_.Clear();
        copy_ = nullptr;
        applyToAll_ = nullptr;
        beforeRow_ = nullptr;
        return built;
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<SharedPtr<Element>> MessageDialog::BuildBeforeButtons(AppMessageType type) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto copy = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto glyph = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    if (!row || !copy || !glyph || !check) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    // 복사 단추다(UE "Copy Message" SimpleButton).
    glyph.Value()->SetDesiredSize(CopyIconSize);
    glyph.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = glyph.Value()->SetStyleBrush(StyleBrush::SvgForeground(icons::Copy, CopyIconSize));
    if (built) {
        built = copy.Value()->Construct(
            {.content = glyph.Value(),
             .contentPadding =
                 UniformMetricPadding(FindMetric(MessageDialogCopyButtonPaddingMetric)),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                 if (auto copied = CopyMessage(); !copied) {
                     Log::Warning(LogMessageDialog, "The message could not be copied: {Error}",
                                  ErrorCodeName(copied.Error()));
                 }
             })});
    }

    if (built) {
        built = copy.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (built) {
        built = SetTextToolTip(*copy.Value(), allocator_, shaper_,
                               Loc("ToolElements.Dialog.CopyMessageToolTip",
                                   "Copy the text in this message to the clipboard (CTRL+C)"));
    }

    if (built) {
        built = row.Value()->TryAddSlot(copy.Value(), {.alignment = StackAlignment::Center});
    }

    // Apply to All이다(UE — 다른 형식은 자리만 차지하고 숨는다).
    if (built) {
        auto label =
            MakePlainLabel(allocator_, shaper_,
                           Loc("ToolElements.Dialog.ApplyToAll", "Apply to All"), NormalFontSize);
        if (!label) {
            return Result<SharedPtr<Element>>::Failure(label.Error());
        }

        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = check.Value()->AddLabel(label.Value());
    }

    if (built) {
        built = SetTextToolTip(
            *check.Value(), allocator_, shaper_,
            Loc("ToolElements.Dialog.ApplyToAllToolTip",
                "Make your choice of Yes or No apply to all remaining items in the current "
                "operation"));
    }

    if (built) {
        check.Value()->SetVisibility(HasApplyToAll(type) ? Visibility::Visible
                                                         : Visibility::Hidden);
        built = row.Value()->TryAddSlot(check.Value(),
                                        {.before = FindMetric(MessageDialogApplyToAllGapMetric),
                                         .alignment = StackAlignment::Center});
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    copy_ = copy.Value();
    applyToAll_ = check.Value();
    beforeRow_ = row.Value().Get();
    return Result<SharedPtr<Element>>::Success(row.Value());
}

void MessageDialog::ApplyStyles(const UiHostServices& host) noexcept {
    CustomDialog::ApplyStyles(host);
    if (!copy_ || !applyToAll_ || !beforeRow_) {
        return;
    }

    const Vec4 copyPadding =
        UniformMetricPadding(host.Metric(MessageDialogCopyButtonPaddingMetric));
    const float gap = host.Metric(MessageDialogApplyToAllGapMetric);
    Result<void> applied = Result<void>::Success();
    if (copy_->GetContentPadding() != copyPadding) {
        applied = copy_->SetContentPadding(copyPadding);
    }

    const StackSlot* slot = applied ? beforeRow_->FindSlotLayout(*applyToAll_) : nullptr;
    if (applied && !slot) {
        applied = Result<void>::Failure(ErrorCode::NotFound);
    }

    if (applied && slot->before != gap) {
        StackSlot next = *slot;
        next.before = gap;
        applied = beforeRow_->SetSlotLayout(*applyToAll_, next);
    }

    if (!applied) {
        Log::Warning(LogMessageDialog,
                     "The message dialog theme spacing could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> MessageDialog::Show(const Element& from, ResultCallback&& onResult) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 대화상자는 닫힐 때까지 창이 쥔다(CustomDialog::Finish가 콜백 동안 붙잡는다). 결과 콜백은
    // 부르기 전에 꺼낸다(콜백 안에서 다른 대화상자를 열어도 섞이지 않게).
    onResult_ = Move(onResult);
    auto shown =
        CustomDialog::Show(from, ClosedCallback::CreateLambda([this](int32 pressed) noexcept {
                               ResultCallback callback = Move(onResult_);
                               callback.ExecuteIfBound(MapResult(pressed));
                           }));
    if (!shown) {
        onResult_.Unbind();
    }

    return shown;
}

AppReturnType MessageDialog::MapResult(int32 pressed) const noexcept {
    // 단추 없이 닫히면 Cancel이다(UE SChoiceDialog Response 초기값).
    if (pressed < 0) {
        return AppReturnType::Cancel;
    }

    const AppReturnType value = ButtonValue(static_cast<usize>(pressed));
    if (applyToAll_ && applyToAll_->GetVisibility() == Visibility::Visible &&
        applyToAll_->GetState() == CheckState::Checked) {
        if (value == AppReturnType::Yes) {
            return AppReturnType::YesAll;
        }

        if (value == AppReturnType::No) {
            return AppReturnType::NoAll;
        }
    }

    return value;
}

AppReturnType MessageDialog::ButtonValue(usize index) const noexcept {
    return index < values_.Size() ? values_[index] : AppReturnType::Cancel;
}

Result<void> MessageDialog::CopyMessage() noexcept {
    if (!platform_.writeClipboardText) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 해석 실패는 ResolveDisplayText가 Error 로그를 남기고 원문 패턴을 담는다 — 화면 레이블과 같은
    // 글자로 복사한다(메모리 부족만 돌려준다 — 접근성 글자와 같은 규칙).
    String copied(allocator_);
    if (!message_.IsEmpty()) {
        auto resolved = ResolveDisplayText(message_, copied);
        if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
            return resolved;
        }
    }

    return platform_.writeClipboardText(copied.View());
}

CheckBox* MessageDialog::ApplyToAllCheckBox() const noexcept {
    return applyToAll_.Get();
}

Button* MessageDialog::CopyButton() const noexcept {
    return copy_.Get();
}

const Text& MessageDialog::MessageText() const noexcept {
    return message_;
}

KeyReply MessageDialog::OnKeyEvent(const KeyEvent& key) noexcept {
    const bool command = (key.chord.control || key.chord.super) && !key.chord.alt;
    if (key.input.type == input::InputEventType::KeyDown && command &&
        key.input.key == input::Key::C) {
        if (auto copied = CopyMessage(); !copied) {
            Log::Warning(LogMessageDialog, "The message could not be copied: {Error}",
                         ErrorCodeName(copied.Error()));
        }

        return KeyReply::Handled();
    }

    return CustomDialog::OnKeyEvent(key);
}

} // namespace rocks::ui
