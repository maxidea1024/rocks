#include "InspectorNameArea.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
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

// 클래스 아이콘 크기와 이름까지의 간격이다(컴포넌트 트리 행과 같다).
constexpr Vec2 NameAreaClassIconSize{16.0f, 16.0f};
constexpr float NameAreaClassIconGap = 6.0f;

ui::StyleBrush NameAreaLockBrush(bool locked) noexcept {
    return ui::StyleBrush::SvgForeground(locked ? ui::icons::Lock : ui::icons::Unlock,
                                         NameAreaLockIconSize);
}

} // namespace

InspectorNameArea::InspectorNameArea(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), icons_(allocator) {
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
    // 이름은 대상이 정해질 때 SetSelectionName이 준다(빈 Text는 묶을 수 없어 빈 글 값이다).
    auto name =
        ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), ui::NormalFontSize);
    auto lock = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto classIcon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto custom = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!stack || !lock || !icon || !classIcon || !custom) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    classIcon.Value()->SetDesiredSize(NameAreaClassIconSize);
    // 대상이 정해질 때 SetClassIcon이 보인다.
    classIcon.Value()->SetVisibility(ui::Visibility::Collapsed);
    icon.Value()->SetDesiredSize(NameAreaLockIconSize);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = icon.Value()->SetStyleBrush(NameAreaLockBrush(false));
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
        built = stack.Value()->TryAddSlot(
            classIcon.Value(),
            ui::StackSlot{.before = NameAreaClassIconGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(name.Value(),
                                          ui::StackSlot{.rule = ui::StackSizeRule::Fill,
                                                        .before = InspectorNameAreaPadding,
                                                        .crossBefore = InspectorNameAreaPadding,
                                                        .crossAfter = InspectorNameAreaPadding,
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

    name.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    stack_ = stack.Value();
    classIcon_ = classIcon.Value();
    name_ = name.Value();
    custom_ = custom.Value();
    lock_ = lock.Value();
    lockIcon_ = icon.Value();
    return Result<void>::Success();
}

Result<void> InspectorNameArea::SetSelectionName(const Text& name) noexcept {
    if (!name_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto bound = ui::BindPlainLabel(*name_, shaper_, name, ui::NormalFontSize);
    if (bound) {
        InvalidateLayout();
    }

    return bound;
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
