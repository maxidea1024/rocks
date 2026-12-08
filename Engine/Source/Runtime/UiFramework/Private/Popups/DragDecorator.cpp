#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogDragDecorator{"UiFramework.DragDecorator"};

} // namespace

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

    // 아이콘 칸은 오른쪽만 띄운다(UE FDecoratedDragDropOp 아이콘 칸 Padding(0, 0, 3, 0) —
    // DecoratedDragDropOp.h 61행).
    const StackPanel::SlotArgs slots[] = {
        {.size = StackSlot{.after = FindMetric(DragDecoratorIconGapMetric)},
         .align = StackAlignment::Center,
         .content = icon.Value()},
        {.align = StackAlignment::Center, .content = label.Value()}};
    // 바탕은 메뉴 테두리다(UE Graph.ConnectorFeedback.Border — 메뉴 바탕 상자). 활성 앱 스타일의
    // "ComboButton"을 따르고 바뀌면 ApplyStyles가 다시 넣는다.
    const ComboButtonStyle& style =
        FindStyle<ComboButtonStyle>(ComboButtonStyleName, DefaultComboButtonStyle());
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
    row_ = row.Value();
    label_ = label.Value();
    auto ready = SetIcon(args.icon);
    if (ready) {
        ready = SetText(args.text);
    }

    return ready;
}

void DragDecorator::ApplyStyles(const UiHostServices& host) noexcept {
    Frame::ApplyStyles(host);
    if (!row_ || !icon_) {
        return;
    }

    const ComboButtonStyle* found = host.FindStyle<ComboButtonStyle>(ComboButtonStyleName);
    const ComboButtonStyle& style = found ? *found : DefaultComboButtonStyle();
    auto applied = SetStyleBrush(style.menuBorder);
    if (applied) {
        applied = SetPadding(style.menuBorderPadding);
    }

    const StackSlot* slot = applied ? row_->FindSlotLayout(*icon_) : nullptr;
    const float gap = host.Metric(DragDecoratorIconGapMetric);
    if (applied && !slot) {
        applied = Result<void>::Failure(ErrorCode::NotFound);
    }

    if (applied && slot->after != gap) {
        StackSlot next = *slot;
        next.after = gap;
        applied = row_->SetSlotLayout(*icon_, next);
    }

    if (!applied) {
        Log::Warning(LogDragDecorator,
                     "The drag decorator theme values could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> DragDecorator::SetText(StringView text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (label_->GetText() == text && !text.IsEmpty()) {
        return Result<void>::Success();
    }

    Text value = Text::FromValue(text);

    auto shaped = shaper_->Shape(*label_, value, fontSize_);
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
