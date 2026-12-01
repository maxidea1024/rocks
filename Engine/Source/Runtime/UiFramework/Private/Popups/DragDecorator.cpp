#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

DragDecorator::DragDecorator(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

Result<void> DragDecorator::Initialize(const Args& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!icon || !label || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const StackPanel::SlotArgs slots[] = {
        {.padding = DragDecoratorIconGap, .align = StackAlignment::Center, .content = icon.Value()},
        {.align = StackAlignment::Center, .content = label.Value()}};
    // 바탕은 메뉴 테두리다(UE Graph.ConnectorFeedback.Border — 메뉴 바탕 상자).
    const ComboButtonStyle& style = DefaultComboButtonStyle();
    auto built = row.Value()->Construct({.slots = slots});
    if (built) {
        built = SetStyleBrush(style.menuBorder);
    }

    if (built) {
        built = SetPadding(style.menuBorderPadding);
    }

    if (built) {
        built = TryAddChild(row.Value());
    }

    if (!built) {
        return built;
    }

    fontSize_ = args.fontSize;
    icon_ = icon.Value();
    label_ = label.Value();
    auto ready = SetIcon(args.icon);
    if (ready) {
        ready = SetText(args.text);
    }

    return ready;
}

Result<void> DragDecorator::SetText(StringView text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (label_->GetText() == text && !text.IsEmpty()) {
        return Result<void>::Success();
    }

    auto value = Text::Invariant(allocator_, text);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto shaped = shaper_->Shape(*label_, value.Value(), fontSize_);
    if (shaped) {
        InvalidateLayout();
    }

    return shaped;
}

StringView DragDecorator::GetText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

Result<void> DragDecorator::SetIcon(Optional<VectorImageKey> icon) noexcept {
    if (!icon_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!icon) {
        iconKey_.Reset();
        icon_->SetVisibility(Visibility::Collapsed);
        return Result<void>::Success();
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icon.Value();
    brush.imageSize = DragDecoratorIconSize;
    auto set = icon_->SetBrush(brush);
    if (set) {
        iconKey_ = icon;
        icon_->SetVisibility(Visibility::HitTestInvisible);
    }

    return set;
}

Optional<VectorImageKey> DragDecorator::GetIcon() const noexcept {
    return iconKey_;
}

} // namespace rocks::ui
