#include <ToolElements/Dialogs/CustomDialog.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/UniformGrid.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Window/ModalWindow.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCustomDialog{"ToolElements.CustomDialog"};
// 아이콘 기본 크기다(UE SMessageDialog IconDesiredSizeOverride 24).
constexpr Vec2 DialogDefaultIconSize = icons::Icon24;

// 칸 값을 change로 고쳐 바뀌었을 때만 다시 넣는다.
template <typename Change>
Result<void> UpdateSlot(StackPanel& panel, const Element& child, Change&& change) noexcept {
    const StackSlot* slot = panel.FindSlotLayout(child);
    if (!slot) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StackSlot next = *slot;
    change(next);
    if (next == *slot) {
        return Result<void>::Success();
    }

    return panel.SetSlotLayout(child, next);
}

bool IsValidLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0;
}

bool IsValidPadding(Vec4 padding) noexcept {
    return IsValidLength(padding.x) && IsValidLength(padding.y) && IsValidLength(padding.z) &&
           IsValidLength(padding.w);
}

} // namespace

CustomDialog::CustomDialog(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)), buttons_(allocator) {
}

CustomDialog::~CustomDialog() noexcept = default;

Result<void> CustomDialog::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const auto validOptional = [](const Optional<Vec4>& padding) noexcept {
        return !padding || IsValidPadding(*padding);
    };
    if (!shaper_ || !args.content || !validOptional(args.rootPadding) ||
        !validOptional(args.buttonAreaPadding) || !validOptional(args.contentAreaPadding) ||
        !args.paddingKeys.root || !args.paddingKeys.buttonArea || !args.paddingKeys.contentArea ||
        !IsValidLength(args.scrollBoxMaxHeight) || !IsValidLength(args.minButtonWidth) ||
        !IsValidLength(args.iconSize.x) || !IsValidLength(args.iconSize.y) ||
        !IsValidLength(args.clientSize.x) || !IsValidLength(args.clientSize.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    rootPadding_ = args.rootPadding;
    buttonAreaPadding_ = args.buttonAreaPadding;
    contentAreaPadding_ = args.contentAreaPadding;
    paddingKeys_ = args.paddingKeys;
    spacing_ = ResolveSpacing(nullptr);
    column_ = column.Value().Get();
    auto content = BuildContentRow(args);
    if (!content) {
        ResetLayoutHandles();
        return Result<void>::Failure(content.Error());
    }

    // 내용 줄이 남은 높이를 채우고(UE FillHeight(1)) 단추 줄은 제 높이다.
    auto built = column.Value()->TryAddSlot(content.Value(), {.rule = StackSizeRule::Fill});
    if (built && !args.buttons.IsEmpty()) {
        auto row = BuildButtonRow(args);
        const Vec4 area = spacing_.buttonArea;
        built = row ? column.Value()->TryAddSlot(row.Value(), {.before = area.y,
                                                               .after = area.w,
                                                               .crossBefore = area.x,
                                                               .crossAfter = area.z})
                    : Result<void>::Failure(row.Error());
        if (built) {
            buttonRow_ = row.Value().Get();
        }
    }

    if (built) {
        built = SetStyleBrush(StyleBrush::Color(ThemeSlot::Panel));
    }

    if (built) {
        built = SetPadding(spacing_.root);
    }

    if (built) {
        built = TryAddChild(column.Value());
    }

    if (!built) {
        // 반쯤 만든 단추 상태를 되돌린다(다시 Initialize해도 번호가 어긋나지 않게).
        ResetLayoutHandles();
        buttons_.Clear();
        confirm_.Reset();
        cancel_.Reset();
        initialFocus_.Reset();
        return built;
    }

    title_ = Move(args.title);
    clientSize_ = args.clientSize;
    autoClose_ = args.autoCloseOnButtonPress;
    initialized_ = true;
    return Result<void>::Success();
}

Result<SharedPtr<Element>> CustomDialog::BuildContentRow(Args& args) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> built = Result<void>::Success();
    if (!args.icon.IsNull()) {
        auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!icon) {
            return Result<SharedPtr<Element>>::Failure(icon.Error());
        }

        const Vec2 size =
            args.iconSize.x > 0 && args.iconSize.y > 0 ? args.iconSize : DialogDefaultIconSize;
        icon.Value()->SetDesiredSize(size);
        icon.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = icon.Value()->SetStyleBrush(StyleBrush::Svg(args.icon, size, args.iconColor));
        if (built) {
            built = row.Value()->TryAddSlot(
                icon.Value(), {.after = spacing_.iconGap, .alignment = args.iconAlignment});
        }

        if (built) {
            icon_ = icon.Value().Get();
        }
    }

    // 내용은 남은 폭을 채운다. 스크롤 상자면 최대 높이를 넘는 내용을 세로로 넘긴다(UE SBox
    // MaxDesiredHeight + SScrollBox).
    SharedPtr<Element> body = args.content;
    if (built && args.useScrollBox) {
        auto scroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
        auto limit = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
        if (!scroll || !limit) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        built = scroll.Value()->TryAddChild(args.content);
        if (built) {
            built = limit.Value()->SetSizeRange(
                {}, {NumericLimits<float>::Max(), args.scrollBoxMaxHeight});
        }

        if (built) {
            built = limit.Value()->TryAddChild(scroll.Value());
        }

        body = limit.Value();
    }

    if (built) {
        const Vec4 pad = spacing_.contentArea;
        built = row.Value()->TryAddSlot(body, {.rule = StackSizeRule::Fill,
                                               .before = pad.x,
                                               .after = pad.z,
                                               .crossBefore = pad.y,
                                               .crossAfter = pad.w});
    }

    if (built) {
        contentRow_ = row.Value().Get();
        body_ = body.Get();
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(row.Value());
}

Result<SharedPtr<Button>> CustomDialog::MakeButton(CustomDialogButton& source,
                                                   usize index) noexcept {
    // 단추 글자는 묶인 레이블, 툴팁은 열 때 묶는다(언어가 바뀌면 다시 푼다 — Docs/Design/
    // Localization 9.2b절 LZ2b4a).
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto label = MakePlainLabel(allocator_, shaper_, BlankIfEmpty(source.text), NormalFontSize);
    if (!button || !label) {
        return Result<SharedPtr<Button>>::Failure(!label ? label.Error() : button.Error());
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = StackAlignment::Center,
         .verticalAlignment = StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([this, index]() noexcept {
             if (auto pressed = PressButton(index); !pressed) {
                 // 닫힌 뒤 같은 입력 묶음의 누름은 예상된 일이다(창이 다음 프레임에 빠진다).
                 if (!open_) {
                     Log::Debug(LogCustomDialog, "Dialog button {Index} was pressed after closing",
                                index);
                 } else {
                     Log::Warning(LogCustomDialog,
                                  "Dialog button {Index} could not be pressed: {Error}", index,
                                  ErrorCodeName(pressed.Error()));
                 }
             }
         })});
    if (built && source.primary) {
        built = button.Value()->SetThemeStyle(PrimaryButtonStyleName, PrimaryButtonStyle());
    }

    if (built && !source.toolTip.IsEmpty()) {
        built = SetTextToolTip(*button.Value(), allocator_, shaper_, source.toolTip);
    }

    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    button.Value()->SetEnabled(source.enabled);
    return Result<SharedPtr<Button>>::Success(button.Value());
}

Result<SharedPtr<Element>> CustomDialog::BuildButtonRow(Args& args) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    // 단추 칸이다(같은 폭이면 격자 — UE SChoiceDialog SUniformGridPanel, 아니면 가로 줄 — UE
    // SCustomDialog SHorizontalBox AutoWidth).
    SharedPtr<UniformGrid> grid;
    SharedPtr<HorizontalStack> line;
    Result<void> built = Result<void>::Success();
    if (args.uniformButtons) {
        auto made = SharedPtr<UniformGrid>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        grid = made.Value();
        buttonGrid_ = grid.Get();
        built = grid->SetCellPadding({spacing_.buttonGap, 0, 0, 0});
        if (built) {
            built = grid->SetMinimumCellSize({args.minButtonWidth, 0});
        }
    } else {
        auto made = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        line = made.Value();
        buttonLine_ = line.Get();
    }

    if (!built || !buttons_.TryReserve(args.buttons.Size())) {
        return Result<SharedPtr<Element>>::Failure(built ? ErrorCode::OutOfMemory : built.Error());
    }

    // 처음 초점 규칙(UE CreateButtonBox): focus 단추를 보면 primary·Confirm 후보를 끈다.
    bool canFocusPrimary = true;
    bool focusedAny = false;
    for (usize i = 0; built && i < args.buttons.Size(); ++i) {
        CustomDialogButton& source = args.buttons[i];
        auto button = MakeButton(source, i);
        if (!button) {
            return Result<SharedPtr<Element>>::Failure(button.Error());
        }

        built = grid ? grid->TryAddSlot(button.Value(), 0, static_cast<uint32>(i))
                     : line->TryAddSlot(button.Value(), {.minSize = args.minButtonWidth,
                                                         .before = spacing_.buttonGap});
        if (!built) {
            break;
        }

        if (source.focus) {
            canFocusPrimary = false;
        }

        const bool last = i + 1 == args.buttons.Size();
        if (source.focus ||
            (canFocusPrimary &&
             (source.primary || source.role == CustomDialogButtonRole::Confirm)) ||
            (last && !focusedAny)) {
            focusedAny = true;
            initialFocus_ = i;
        }

        // 같은 역할이 여럿이면 마지막 단추다(UE "the last with that role").
        if (source.role == CustomDialogButtonRole::Confirm) {
            confirm_ = i;
        } else if (source.role == CustomDialogButtonRole::Cancel) {
            cancel_ = i;
        }

        built = buttons_.TryPushBack(
            {.button = button.Value(), .onClicked = Move(source.onClicked), .role = source.role});
    }

    if (built && args.beforeButtons) {
        built = row.Value()->TryAddSlot(args.beforeButtons, {.alignment = StackAlignment::Center});
    }

    // 단추 칸은 남은 폭의 오른쪽 끝이다(UE HAlign_Right FillWidth(1)).
    if (built) {
        SharedPtr<Element> panel = grid ? SharedPtr<Element>(grid) : SharedPtr<Element>(line);
        built = row.Value()->TryAddSlot(panel, {.rule = StackSizeRule::Fill,
                                                .alignment = StackAlignment::Center,
                                                .mainAlignment = StackAlignment::End});
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(row.Value());
}

void CustomDialog::ApplyStyles(const UiHostServices& host) noexcept {
    Frame::ApplyStyles(host);
    if (!initialized_) {
        return;
    }

    const Spacing next = ResolveSpacing(&host);
    if (next == spacing_) {
        return;
    }

    if (auto applied = ApplySpacing(next); !applied) {
        Log::Warning(LogCustomDialog, "The dialog theme spacing could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

CustomDialog::Spacing CustomDialog::ResolveSpacing(const UiHostServices* host) const noexcept {
    const auto margin = [this, host](const MetricKey<Vec4>& key) noexcept {
        return host ? host->Metric(key) : FindMetric(key);
    };
    const auto length = [this, host](const MetricKey<float>& key) noexcept {
        return host ? host->Metric(key) : FindMetric(key);
    };
    return {.root = rootPadding_ ? *rootPadding_ : margin(*paddingKeys_.root),
            .buttonArea =
                buttonAreaPadding_ ? *buttonAreaPadding_ : margin(*paddingKeys_.buttonArea),
            .contentArea =
                contentAreaPadding_ ? *contentAreaPadding_ : margin(*paddingKeys_.contentArea),
            .iconGap = length(CustomDialogIconGapMetric),
            .buttonGap = length(CustomDialogButtonGapMetric)};
}

Result<void> CustomDialog::ApplySpacing(const Spacing& next) noexcept {
    auto applied = SetPadding(next.root);
    if (applied && column_ && buttonRow_) {
        applied = UpdateSlot(*column_, *buttonRow_, [&next](StackSlot& slot) noexcept {
            slot.before = next.buttonArea.y;
            slot.after = next.buttonArea.w;
            slot.crossBefore = next.buttonArea.x;
            slot.crossAfter = next.buttonArea.z;
        });
    }

    if (applied && contentRow_ && body_) {
        applied = UpdateSlot(*contentRow_, *body_, [&next](StackSlot& slot) noexcept {
            slot.before = next.contentArea.x;
            slot.after = next.contentArea.z;
            slot.crossBefore = next.contentArea.y;
            slot.crossAfter = next.contentArea.w;
        });
    }

    if (applied && contentRow_ && icon_) {
        applied = UpdateSlot(*contentRow_, *icon_,
                             [&next](StackSlot& slot) noexcept { slot.after = next.iconGap; });
    }

    if (applied && buttonGrid_) {
        applied = buttonGrid_->SetCellPadding({next.buttonGap, 0, 0, 0});
    }

    for (usize i = 0; applied && buttonLine_ && i < buttons_.Size(); ++i) {
        applied = UpdateSlot(*buttonLine_, *buttons_[i].button,
                             [&next](StackSlot& slot) noexcept { slot.before = next.buttonGap; });
    }

    if (applied) {
        spacing_ = next;
    }

    return applied;
}

void CustomDialog::ResetLayoutHandles() noexcept {
    column_ = nullptr;
    contentRow_ = nullptr;
    buttonRow_ = nullptr;
    icon_ = nullptr;
    body_ = nullptr;
    buttonGrid_ = nullptr;
    buttonLine_ = nullptr;
}

Result<void> CustomDialog::Show(const Element& from, ClosedCallback&& onClosed) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (open_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    SharedPtr<CustomDialog> self = SharedFromThis();
    if (!self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 창 제목은 연 요소의 창 언어로 풀어 넘긴다(열린 뒤 언어가 바뀌면 다시 푸는 일은 LZ2b5 —
    // Docs/Design/Localization 9.2b절). 해석 실패는 ResolveDisplayText가 Error 로그를 남기고 원문
    // 패턴을 담으므로 그 제목으로 연다(메모리 부족만 돌려준다).
    String title(allocator_);
    if (!title_.IsEmpty()) {
        auto resolved = from.ResolveDisplayText(title_, title);
        if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
            return resolved;
        }
    }

    // 창 X·Alt+F4는 단추 없이 닫는다(UE OnClosed — LastPressedButton -1).
    // 창이 대화상자보다 오래 갈 수 있어 약하게 잡는다. 호스트가 창을 그냥 빼도(owner 창이 빠짐)
    // 결과를 알린다(UE 창 닫힘 OnClosed — 사유와 무관).
    WeakPtr<CustomDialog> weak = self;
    ModalWindowRequest request{
        .title = title.View(),
        .size = clientSize_,
        .onCloseRequested = Delegate<void()>::CreateLambda([weak]() noexcept {
            const SharedPtr<CustomDialog> dialog = weak.Lock();
            if (!dialog) {
                return;
            }

            if (auto closed = dialog->Close(CustomDialogClosed); !closed) {
                Log::Warning(LogCustomDialog, "The dialog could not close: {Error}",
                             ErrorCodeName(closed.Error()));
            }
        }),
        .onRemoved = Delegate<void()>::CreateLambda([weak]() noexcept {
            if (const SharedPtr<CustomDialog> dialog = weak.Lock()) {
                dialog->HandleRemoved();
            }
        })};
    auto opened = OpenModalWindow(from, Move(request), SharedPtr<Element>(self));
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    modalId_ = opened.Value();
    open_ = true;
    lastPressed_ = CustomDialogClosed;
    onClosed_ = Move(onClosed);
    FocusInitialButton();
    return Result<void>::Success();
}

void CustomDialog::FocusInitialButton() noexcept {
    if (!initialFocus_) {
        return;
    }

    // 모달 창 안 Application이다(UE SetWidgetToFocusOnActivate). 창 호스트가 내용을 바로 붙인다.
    Application* app = Application::Find(*this);
    if (!app) {
        Log::Debug(LogCustomDialog, "The dialog is not in an application; no initial focus");
        return;
    }

    if (auto focused = app->SetFocus(0, buttons_[initialFocus_.Value()].button); !focused) {
        Log::Debug(LogCustomDialog, "The dialog button could not take focus: {Error}",
                   ErrorCodeName(focused.Error()));
    }
}

Result<void> CustomDialog::Close(int32 result) noexcept {
    if (!open_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Finish(result, nullptr);
    return Result<void>::Success();
}

void CustomDialog::Finish(int32 result, Delegate<void()>* pressed) noexcept {
    // 창이 대화상자를 쥐고 있다 — 닫기·콜백 동안 놓여도 이 함수 끝까지 산다.
    SharedPtr<CustomDialog> keep = SharedFromThis();
    ClosedCallback closed{};
    if (open_) {
        open_ = false;
        const ModalWindowId id = modalId_;
        modalId_ = 0;
        closed = Move(onClosed_);
        if (auto removed = CloseModalWindow(*this, id); !removed) {
            Log::Warning(LogCustomDialog, "The dialog window could not close: {Error}",
                         ErrorCodeName(removed.Error()));
        }
    }

    if (pressed) {
        pressed->ExecuteIfBound();
    }

    closed.ExecuteIfBound(result);
}

void CustomDialog::HandleRemoved() noexcept {
    if (!open_) {
        return;
    }

    // 창은 이미 빠졌다 — CloseModalWindow 없이 결과만 알린다.
    SharedPtr<CustomDialog> keep = SharedFromThis();
    open_ = false;
    modalId_ = 0;
    ClosedCallback closed = Move(onClosed_);
    Log::Debug(LogCustomDialog, "The dialog window was removed by its host");
    closed.ExecuteIfBound(CustomDialogClosed);
}

bool CustomDialog::IsOpen() const noexcept {
    return open_;
}

int32 CustomDialog::LastPressedButton() const noexcept {
    return lastPressed_;
}

Result<void> CustomDialog::PressButton(usize index) noexcept {
    if (index >= buttons_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 닫힌 뒤(창이 다음 프레임에 빠지기 전) 들어온 누름은 무시한다 — 콜백이 두 번 불리지 않게.
    if (!open_ || !buttons_[index].button->IsEnabled()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 콜백 동안 놓여도 이 함수 끝까지 산다(아래에서 buttons_를 다시 만진다).
    SharedPtr<CustomDialog> keep = SharedFromThis();
    lastPressed_ = static_cast<int32>(index);
    // 콜백이 단추를 바꿀 수 있으므로 꺼내서 부른다(대화상자는 Finish가 붙잡는다).
    Delegate<void()> callback = Move(buttons_[index].onClicked);
    if (autoClose_) {
        Finish(lastPressed_, &callback);
    } else {
        callback.ExecuteIfBound();
    }

    if (index < buttons_.Size() && !buttons_[index].onClicked.IsBound()) {
        buttons_[index].onClicked = Move(callback);
    }

    return Result<void>::Success();
}

usize CustomDialog::ButtonCount() const noexcept {
    return buttons_.Size();
}

Button* CustomDialog::ButtonAt(usize index) const noexcept {
    return index < buttons_.Size() ? buttons_[index].button.Get() : nullptr;
}

Result<void> CustomDialog::SetButtonEnabled(usize index, bool enabled) noexcept {
    if (index >= buttons_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    buttons_[index].button->SetEnabled(enabled);
    return Result<void>::Success();
}

Optional<usize> CustomDialog::InitialFocusButton() const noexcept {
    return initialFocus_;
}

ModalWindowId CustomDialog::ModalId() const noexcept {
    return modalId_;
}

KeyReply CustomDialog::OnKeyEvent(const KeyEvent& key) noexcept {
    // 열린 동안의 수식 키 없는 첫 누름만 받는다(UE FDialogCommands — 조합 Enter·Escape, 반복 없음).
    const bool modified = key.chord.shift || key.chord.control || key.chord.alt || key.chord.super;
    if (!open_ || key.input.type != input::InputEventType::KeyDown || key.input.repeat ||
        modified) {
        return Frame::OnKeyEvent(key);
    }

    // Enter·Escape 단축키다(UE FDialogCommands Confirm·Cancel). 초점 단추가 Enter를 먼저 받는다.
    if (key.input.key == input::Key::Enter && confirm_) {
        if (auto pressed = PressButton(confirm_.Value()); !pressed) {
            Log::Debug(LogCustomDialog, "The confirm button did not run: {Error}",
                       ErrorCodeName(pressed.Error()));
        }

        return KeyReply::Handled();
    }

    if (key.input.key == input::Key::Escape) {
        if (cancel_) {
            if (auto pressed = PressButton(cancel_.Value()); !pressed) {
                Log::Debug(LogCustomDialog, "The cancel button did not run: {Error}",
                           ErrorCodeName(pressed.Error()));
            }

            return KeyReply::Handled();
        }

        // Cancel 단추가 없으면 창을 닫는다(Rocks — UE는 아무것도 하지 않는다, 41.3절 a3b).
        Finish(CustomDialogClosed, nullptr);
        return KeyReply::Handled();
    }

    return Frame::OnKeyEvent(key);
}

} // namespace rocks::ui
