#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

Vec4 UniformPadding(float value) noexcept {
    return {value, value, value, value};
}

constexpr LogCategory LogEditableComboBox{"UiFramework.EditableComboBox"};
constexpr Vec2 ConfirmIconSize{16, 16};

} // namespace

EditableComboBox::EditableComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                   Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      addTip_(allocator), removeTip_(allocator), renameTip_(allocator) {
}

EditableComboBox::~EditableComboBox() noexcept = default;

Result<SharedPtr<Button>> EditableComboBox::MakeIconButton(VectorImageKey icon, Vec2 size,
                                                           const String& toolTip) noexcept {
    auto image = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!image || !button) {
        return Result<SharedPtr<Button>>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = image.Value()->SetStyleBrush(StyleBrush::SvgForeground(icon, size));
    if (built) {
        image.Value()->SetDesiredSize(size);
        image.Value()->SetVisibility(Visibility::HitTestInvisible);
        built = button.Value()->Construct(
            {.content = image.Value(),
             .style = NoBorderButtonStyle(),
             .contentPadding = UniformPadding(FindMetric(EditableComboButtonPaddingMetric))});
    }

    if (built && !toolTip.IsEmpty()) {
        const String* tip = &toolTip;
        built = button.Value()->SetToolTipFactory(
            ToolTipFactory::CreateLambda([this, tip]() noexcept -> Result<SharedPtr<Element>> {
                auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(tip->View()),
                                            ToolTipTextSize(*this));
                auto made = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
                if (!label || !made) {
                    return Result<SharedPtr<Element>>::Failure(!label ? label.Error()
                                                                      : made.Error());
                }

                auto constructed = made.Value()->Construct({.text = label.Value()});
                if (!constructed) {
                    return Result<SharedPtr<Element>>::Failure(constructed.Error());
                }

                return Result<SharedPtr<Element>>::Success(made.Value());
            }));
    }

    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    return button;
}

Result<void> EditableComboBox::Initialize(Args&& args) noexcept {
    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto tips = addTip_.TryAssign(args.addToolTip);
    if (tips) {
        tips = removeTip_.TryAssign(args.removeToolTip);
    }

    if (tips) {
        tips = renameTip_.TryAssign(args.renameToolTip);
    }

    if (!tips) {
        return tips;
    }

    auto combo = SharedPtr<TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!combo || !box || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    onSelection_ = Move(args.onSelectionChanged);
    auto built = combo.Value()->Initialize(
        {.options = args.options,
         .selected = args.selected,
         .fontSize = args.fontSize,
         .onSelectionChanged = SelectionHandler::CreateLambda(
             [this](int32 index, StringView text, SelectionCause cause) noexcept {
                 UpdateButtons();
                 onSelection_.ExecuteIfBound(index, text, cause);
             })});
    if (built) {
        built = box.Value()->Initialize({}, args.fontSize > 0 ? args.fontSize : NormalFontSize);
    }

    // 확인 버튼은 툴팁이 없다(UE).
    const String noToolTip(allocator_);
    auto confirm = MakeIconButton(icons::MenuCheck, ConfirmIconSize, noToolTip);
    auto rename = MakeIconButton(icons::Ellipsis, icons::Icon12, renameTip_);
    auto add = MakeIconButton(icons::Plus, icons::Icon12, addTip_);
    auto remove = MakeIconButton(icons::CloseSmall, icons::Icon12, removeTip_);
    if (built && (!confirm || !rename || !add || !remove)) {
        built = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 콤보·편집 상자가 같은 자리(채움 칸)를 번갈아 쓴다. 칸 여백은 지금 테마 값(붙기 전이면 기본
    // 단계 값)으로 만들고 이후 바뀌면 ApplyStyles가 맞춘다.
    const float slotPadding = FindMetric(EditableComboSlotPaddingMetric);
    const StackPanel::SlotArgs slots[] = {
        {.size = Fill(1), .padding = slotPadding, .content = combo.Value()},
        {.size = Fill(1), .padding = slotPadding, .content = box.Value()},
        {.padding = slotPadding,
         .align = StackAlignment::Center,
         .content = confirm ? confirm.Value() : SharedPtr<Button>{}},
        {.padding = slotPadding,
         .align = StackAlignment::Center,
         .content = rename ? rename.Value() : SharedPtr<Button>{}},
        {.padding = slotPadding,
         .align = StackAlignment::Center,
         .content = add ? add.Value() : SharedPtr<Button>{}},
        {.padding = slotPadding,
         .align = StackAlignment::Center,
         .content = remove ? remove.Value() : SharedPtr<Button>{}}};
    if (built) {
        built = row.Value()->Construct({.slots = slots});
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    if (!built) {
        return built;
    }

    row_ = row.Value();
    combo_ = combo.Value();
    box_ = box.Value();
    confirm_ = confirm.Value();
    rename_ = rename.Value();
    add_ = add.Value();
    remove_ = remove.Value();
    renameVisible_ = args.renameVisible;
    onAdd_ = Move(args.onAdd);
    onRemove_ = Move(args.onRemove);
    onGetEditableText_ = Move(args.onGetEditableText);
    onRenamed_ = Move(args.onRenamed);
    box_->SetVisibility(Visibility::Collapsed);
    confirm_->SetVisibility(Visibility::Collapsed);
    rename_->SetVisibility(renameVisible_ ? Visibility::Visible : Visibility::Collapsed);
    add_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { onAdd_.ExecuteIfBound(); }));
    remove_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { onRemove_.ExecuteIfBound(); }));
    rename_->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        if (auto begun = BeginRename(); !begun) {
            Log::Warning(LogEditableComboBox, "The combo item rename could not start: {Error}",
                         ErrorCodeName(begun.Error()));
        }
    }));
    confirm_->SetOnClicked(Delegate<void()>::CreateLambda(
        [this]() noexcept { FinishRename(box_->Editor().GetText(), TextCommitReason::Enter); }));
    // 편집기는 Escape에 되돌리기만 하고 확정하지 않는다 — 이름 바꾸기 취소로 먼저 받는다.
    box_->Editor().SetOnKeyPreview(
        Delegate<KeyReply(const KeyEvent&)>::CreateLambda([this](const KeyEvent& key) noexcept {
            if (key.input.type == input::InputEventType::KeyDown &&
                key.input.key == input::Key::Escape && renaming_) {
                FinishRename(box_->Editor().GetText(), TextCommitReason::Cleared);
                return KeyReply::Handled();
            }

            return KeyReply::Unhandled();
        }));
    box_->Editor().SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept { FinishRename(text, reason); }));
    UpdateButtons();
    return Result<void>::Success();
}

Result<void> EditableComboBox::BeginRename() noexcept {
    if (!row_ || renaming_ || combo_->SelectedIndex() < 0 || !onGetEditableText_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(allocator_);
    if (!onGetEditableText_.Execute(text)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = box_->Editor().SetText(text.View());
    if (!set) {
        return set;
    }

    renaming_ = true;
    combo_->SetVisibility(Visibility::Collapsed);
    rename_->SetVisibility(Visibility::Collapsed);
    box_->SetVisibility(Visibility::Visible);
    confirm_->SetVisibility(Visibility::Visible);
    UpdateButtons();
    if (Application* app = Application::Find(*this)) {
        if (auto focused = app->SetFocus(0, *box_); !focused) {
            Log::Warning(LogEditableComboBox, "The rename box could not take focus: {Error}",
                         ErrorCodeName(focused.Error()));
        }
    }

    return Result<void>::Success();
}

void EditableComboBox::MoveFocusToCombo(Application& app) noexcept {
    if (auto moved = app.SetFocus(0, *combo_->Combo()); !moved) {
        Log::Warning(LogEditableComboBox, "Focus could not return to the combo: {Error}",
                     ErrorCodeName(moved.Error()));
    }
}

void EditableComboBox::QueueFocusToCombo() noexcept {
    const SharedPtr<UiHostServices> host = FindUiHostServicesRef();
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!host || !self) {
        // 부모 없는 루트이거나 트리에서 빠졌다 — 옮길 때까지 붙잡을 길이 없다.
        return;
    }

    auto queued = host->DeferFrameAction(
        Delegate<void()>::CreateLambda([weak = WeakPtr<Element>(self)]() noexcept {
            const SharedPtr<Element> element = weak.Lock();
            Application* app = element ? Application::Find(*element) : nullptr;
            if (!app) {
                return;
            }

            auto& combo = StaticElementCast<EditableComboBox>(*element);
            const SharedPtr<Element> focus = app->GetFocus(0);
            const bool lost =
                !focus || focus->IsWithin(*combo.box_) || focus->IsWithin(*combo.confirm_);
            if (lost && !combo.renaming_) {
                combo.MoveFocusToCombo(*app);
            }
        }));
    if (!queued) {
        Log::Warning(LogEditableComboBox, "Focus could not return to the combo: {Error}",
                     ErrorCodeName(queued.Error()));
    }
}

void EditableComboBox::FinishRename(StringView text, TextCommitReason reason) noexcept {
    if (!renaming_) {
        return;
    }

    renaming_ = false;
    // 접힐 편집 상자·확인 버튼에 초점이 있었는지 먼저 본다(보이기를 되돌린 뒤 콤보로 옮긴다 —
    // UE HandleAcceptButtonClicked, 보이지 않는 요소가 키를 받지 않게).
    Application* app = Application::Find(*this);
    const SharedPtr<Element> focus = app ? app->GetFocus(0) : SharedPtr<Element>{};
    const bool focusInside = focus && (focus->IsWithin(*box_) || focus->IsWithin(*confirm_));
    box_->SetVisibility(Visibility::Collapsed);
    confirm_->SetVisibility(Visibility::Collapsed);
    combo_->SetVisibility(Visibility::Visible);
    rename_->SetVisibility(renameVisible_ ? Visibility::Visible : Visibility::Collapsed);
    UpdateButtons();
    if (focusInside) {
        // 확인 버튼을 누르면 초점이 버튼으로 옮겨 가는 중에 상자가 FocusLost로 확정한다. 이동 중의
        // SetFocus는 Busy이므로 이동이 끝난 다음 프레임에 옮긴다.
        if (reason == TextCommitReason::FocusLost) {
            QueueFocusToCombo();
        } else {
            MoveFocusToCombo(*app);
        }
    }

    // 취소(Escape)는 알리지 않는다(UE SEditableComboBox 333행).
    if (reason != TextCommitReason::Cleared) {
        onRenamed_.ExecuteIfBound(text, reason);
    }
}

void EditableComboBox::UpdateButtons() noexcept {
    if (!row_) {
        return;
    }

    const bool selected = combo_->SelectedIndex() >= 0;
    add_->SetEnabled(!renaming_);
    remove_->SetEnabled(!renaming_ && selected);
    rename_->SetEnabled(!renaming_ && selected && onGetEditableText_.IsBound());
}

bool EditableComboBox::IsRenaming() const noexcept {
    return renaming_;
}

TextComboBox* EditableComboBox::Combo() const noexcept {
    return combo_.Get();
}

EditableTextBox* EditableComboBox::RenameBox() const noexcept {
    return box_.Get();
}

Button* EditableComboBox::AddButton() const noexcept {
    return add_.Get();
}

Button* EditableComboBox::RemoveButton() const noexcept {
    return remove_.Get();
}

Button* EditableComboBox::RenameButton() const noexcept {
    return rename_.Get();
}

Button* EditableComboBox::ConfirmButton() const noexcept {
    return confirm_.Get();
}

Vec2 EditableComboBox::ComputeDesiredSize(float) const noexcept {
    return row_ ? row_->SlotDesiredSize() : Vec2{};
}

Result<void> EditableComboBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return row_ ? row_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                : Result<void>::Success();
}

void EditableComboBox::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!row_) {
        return;
    }

    const float slot = host.Metric(EditableComboSlotPaddingMetric);
    const Vec4 button = UniformPadding(host.Metric(EditableComboButtonPaddingMetric));
    const Element* cells[] = {combo_.Get(),  box_.Get(), confirm_.Get(),
                              rename_.Get(), add_.Get(), remove_.Get()};
    for (const Element* cell : cells) {
        if (cell) {
            (void)row_->SetSlotPadding(*cell, slot);
        }
    }

    Button* buttons[] = {confirm_.Get(), rename_.Get(), add_.Get(), remove_.Get()};
    for (Button* each : buttons) {
        if (each) {
            (void)each->SetContentPadding(button);
        }
    }
}

} // namespace rocks::ui
