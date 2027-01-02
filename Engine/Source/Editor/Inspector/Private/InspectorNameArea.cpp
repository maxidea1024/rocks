#include "InspectorNameArea.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 잠금 단추 툴팁이다(UE "Locks the current selection into the Details panel" — 패널 이름만 바꿈).
constexpr TextLiteral NameAreaLockToolTip =
    Loc("Inspector.LockToolTip", "Locks the current selection into the Inspector");
// 잠금 아이콘 크기다(UE PropertyWindow.Locked — 16).
constexpr Vec2 NameAreaLockIconSize{16.0f, 16.0f};

// 클래스 아이콘 크기다.
constexpr Vec2 NameAreaClassIconSize{16.0f, 16.0f};

ui::StyleBrush NameAreaLockBrush(bool locked) noexcept {
    return ui::StyleBrush::SvgForeground(locked ? ui::icons::Lock : ui::icons::Unlock,
                                         NameAreaLockIconSize);
}

} // namespace

InspectorNameArea::InspectorNameArea(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), icons_(allocator),
      shownName_(allocator), shownToolTip_(allocator) {
}

InspectorNameArea::~InspectorNameArea() noexcept = default;

Result<void> InspectorNameArea::Initialize() noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    // 글은 대상이 정해질 때 SetSelection이 준다(빈 Text는 묶을 수 없어 빈 글 값이다).
    auto name = SharedPtr<ui::InlineEditableText>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    auto count =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), ui::NormalFontSize);
    auto marker = ui::MakeEllipsisMarker(allocator_, shaper_, InspectorNameFontSize);
    auto lock = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto classIcon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto custom = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!name || !count || !marker) {
        return Result<void>::Failure(!name    ? name.Error()
                                     : !count ? count.Error()
                                              : marker.Error());
    }

    if (!stack || !lock || !icon || !classIcon || !custom) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 이름을 고칠 수 있는지는 SetSelection이 정한다.
    auto built = name.Value()->Initialize(
        {.fontSize = InspectorNameFontSize,
         .readOnly = true,
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return !editing_.verify.IsBound() || editing_.verify.Execute(text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 CommitName(text, reason);
             })});
    if (!built) {
        return built;
    }

    ui::TextLabel& nameLabel = *name.Value()->Label();
    nameLabel.SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    nameLabel.SetEllipsisMarker(marker.Value());
    nameLabel.SetOverflow(ui::TextOverflow::End);
    name.Value()->SetClipping(ui::ElementClipping::OnDemand);
    count.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    count.Value()->SetOverflow(ui::TextOverflow::End);
    count.Value()->SetVisibility(ui::Visibility::Collapsed);
    classIcon.Value()->SetDesiredSize(NameAreaClassIconSize);
    // 대상이 정해질 때 SetClassIcon이 보인다.
    classIcon.Value()->SetVisibility(ui::Visibility::Collapsed);
    icon.Value()->SetDesiredSize(NameAreaLockIconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    built = icon.Value()->SetStyleBrush(NameAreaLockBrush(false));
    // UE SDetailNameArea 잠금 단추: SimpleButton, 내용 여백 4·2, 가운데 아이콘.
    if (built) {
        built = lock.Value()->Construct(
            {.content = icon.Value(),
             .contentPadding = {InspectorLockContentPaddingX, InspectorLockContentPaddingY,
                                InspectorLockContentPaddingX, InspectorLockContentPaddingY},
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda(
                 [this]() noexcept { lockClicked_.ExecuteIfBound(); })});
    }

    if (built) {
        built = lock.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*lock.Value(), allocator_, shaper_, Text(NameAreaLockToolTip));
    }

    if (built) {
        built = stack.Value()->TryAddSlot(classIcon.Value(),
                                          ui::StackSlot{.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(name.Value(),
                                          ui::StackSlot{.rule = ui::StackSizeRule::Fill,
                                                        .before = InspectorNameBefore,
                                                        .after = InspectorNameAfter,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(count.Value(),
                                          ui::StackSlot{.rule = ui::StackSizeRule::Fill,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(custom.Value(),
                                          ui::StackSlot{.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(lock.Value(),
                                          ui::StackSlot{.before = InspectorLockSlotPadding,
                                                        .after = InspectorLockSlotPadding,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = TryAddChild(stack.Value());
    }

    if (!built) {
        return built;
    }

    stack_ = stack.Value();
    classIcon_ = classIcon.Value();
    name_ = name.Value();
    count_ = count.Value();
    custom_ = custom.Value();
    lock_ = lock.Value();
    lockIcon_ = icon.Value();
    return Result<void>::Success();
}

Result<void> InspectorNameArea::SetSelection(InspectorNameShown&& shown) noexcept {
    if (!name_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    shown_ = Move(shown);
    const bool many = !shown_.count.IsEmpty();
    name_->SetReadOnly(!shown_.editable || !CanEditName());
    count_->SetVisibility(many ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    auto bound = ShowName();
    if (bound && many) {
        bound = ui::BindPlainLabel(*count_, shaper_, shown_.count, ui::NormalFontSize);
    }

    if (bound) {
        bound = ShowNameToolTip();
    }

    InvalidateLayout();
    return bound;
}

Result<void> InspectorNameArea::ShowNameToolTip() noexcept {
    auto text = ResolveText(ui::BlankIfEmpty(shown_.toolTip), CurrentTextContext());
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 다시 달면 떠 있는 툴팁이 닫힌다. 같은 글이면 그대로 둔다.
    if (text.Value().value.View() == shownToolTip_.View()) {
        return Result<void>::Success();
    }

    if (auto copied = shownToolTip_.TryAssign(text.Value().value.View()); !copied) {
        return copied;
    }

    return shown_.toolTip.IsEmpty()
               ? name_->SetToolTipFactory({})
               : ui::SetTextToolTip(*name_, allocator_, shaper_, shown_.toolTip);
}

Result<void> InspectorNameArea::ShowName() noexcept {
    if (name_->IsInEditMode()) {
        return Result<void>::Success();
    }

    const TextContextSnapshot context = CurrentTextContext();
    auto text = ResolveText(ui::BlankIfEmpty(shown_.name), context);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    if (auto copied = shownName_.TryAssign(text.Value().value.View()); !copied) {
        return copied;
    }

    return name_->SetText(shownName_.View());
}

void InspectorNameArea::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!name_) {
        return;
    }

    if (auto shown = ShowName(); !shown) {
        Log::Warning(LogInspector, "The Inspector could not show the selection name ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void InspectorNameArea::SetNameEditing(InspectorNameEditing&& editing) noexcept {
    editing_ = Move(editing);
}

bool InspectorNameArea::CanEditName() const noexcept {
    return editing_.commit.IsBound() && (!editing_.canEdit.IsBound() || editing_.canEdit.Execute());
}

void InspectorNameArea::CommitName(StringView text, ui::TextCommitReason reason) noexcept {
    // 취소는 원래 글로 온다. 이름이 빈 Actor는 타입 이름을 보이므로, 바꾸지 않은 글을 이름으로
    // 적지 않는다.
    if (reason != ui::TextCommitReason::Cleared && text != shownName_.View() && CanEditName()) {
        editing_.commit.Execute(text);
    }

    // 고치는 동안 미룬 이름을 보인다(거절된 글도 모델의 이름으로 돌아간다).
    if (auto shown = ShowName(); !shown) {
        Log::Warning(LogInspector, "The Inspector could not show the selection name ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void InspectorNameArea::SetClassIcon(TypeRegistry* types, TypeId type) noexcept {
    if (!classIcon_) {
        return;
    }

    if (types == nullptr) {
        classIcon_->SetVisibility(ui::Visibility::Collapsed);
        InvalidateLayout();
        return;
    }

    if (auto set = classIcon_->SetStyleBrush(ui::StyleBrush::Svg(
            icons_.Find(types, type), NameAreaClassIconSize, ui::ThemeSlot::White));
        !set) {
        Log::Warning(LogInspector, "The Inspector class icon could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }

    classIcon_->SetVisibility(ui::Visibility::HitTestInvisible);
    InvalidateLayout();
}

void InspectorNameArea::SetLocked(bool locked) noexcept {
    if (!lockIcon_) {
        return;
    }

    if (auto set = lockIcon_->SetStyleBrush(NameAreaLockBrush(locked)); !set) {
        Log::Warning(LogInspector, "The Inspector lock icon could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

void InspectorNameArea::SetOnLockClicked(Delegate<void()>&& callback) noexcept {
    lockClicked_ = Move(callback);
}

Result<void> InspectorNameArea::SetCustomContent(const SharedPtr<ui::Element>& content) noexcept {
    if (!custom_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (custom_->ChildCount() != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return custom_->TryAddSlot(content, ui::StackSlot{.before = InspectorLockSlotPadding,
                                                      .alignment = ui::StackAlignment::Center});
}

ui::TextLabel* InspectorNameArea::NameLabel() const noexcept {
    return !shown_.count.IsEmpty() ? count_.Get() : name_ ? name_->Label() : nullptr;
}

ui::InlineEditableText* InspectorNameArea::NameEditor() const noexcept {
    return name_.Get();
}

ui::Button* InspectorNameArea::LockButton() const noexcept {
    return lock_.Get();
}

ui::Frame* InspectorNameArea::ClassIcon() const noexcept {
    return classIcon_.Get();
}

Vec2 InspectorNameArea::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> InspectorNameArea::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
