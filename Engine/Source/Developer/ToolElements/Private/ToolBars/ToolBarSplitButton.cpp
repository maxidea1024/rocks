#include <Core/Math/MathUtility.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <ToolElements/ToolBars/ToolBarSplitButton.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

ToolBarSplitButton::ToolBarSplitButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

Result<void> ToolBarSplitButton::Initialize(InitArgs&& args) noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.block || !args.block->split || !args.style) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto action = SharedPtr<ToolBarButton>::TryMake(allocator_, allocator_, shaper_);
    auto combo = SharedPtr<ToolBarComboButton>::TryMake(allocator_, allocator_, shaper_);
    if (!action || !combo) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const ToolBarStyle& style = *args.style;
    // 누르기만 하는 동작이면 콤보는 그 단추의 설정이다(UE: EUserInterfaceActionType::Button이면
    // SettingsComboButton).
    const ComboButtonStyle& comboStyle = args.block->check == MenuCheckKind::None
                                             ? style.settingsComboButton
                                         : style.splitComboButton ? *style.splitComboButton
                                                                  : style.comboButton;
    hovered_ = style.blockHovered;
    auto made = action.Value()->Initialize(
        {.block = args.block, .kind = args.kind, .style = &style, .commands = Move(args.commands)});
    if (made) {
        made = combo.Value()->Initialize({.block = args.block,
                                          .kind = args.kind,
                                          .style = &style,
                                          .comboStyle = &comboStyle,
                                          .showLabel = args.showLabel,
                                          .hasDownArrow = args.block->downArrow,
                                          .focusable = args.kind == ToolBarKind::Normal});
    }

    if (made) {
        made = TryAddChild(action.Value());
    }

    if (made) {
        made = TryAddChild(combo.Value());
    }

    if (!made) {
        return made;
    }

    action_ = action.Value();
    combo_ = combo.Value();
    if (!args.block->isVisible.IsBound()) {
        return Result<void>::Success();
    }

    return BindVisibility(Delegate<Visibility()>::CreateLambda([block = args.block]() noexcept {
        return block->isVisible.Execute() ? Visibility::SelfHitTestInvisible
                                          : Visibility::Collapsed;
    }));
}

ToolBarButton* ToolBarSplitButton::Action() const noexcept {
    return action_.Get();
}

ToolBarComboButton* ToolBarSplitButton::Combo() const noexcept {
    return combo_.Get();
}

Vec2 ToolBarSplitButton::ComputeDesiredSize(float) const noexcept {
    if (!combo_) {
        return {};
    }

    const Vec2 action = action_->GetDesiredSize();
    const Vec2 combo = combo_->GetDesiredSize();
    return {action.x + combo.x, math::Max(action.y, combo.y)};
}

Result<void> ToolBarSplitButton::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!combo_) {
        return Result<void>::Success();
    }

    const float width = math::Min(action_->GetDesiredSize().x, geometry.size.x);
    auto placed = action_->ArrangeIfNeeded(
        GetGeometry().MakeChild({width, geometry.size.y}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!placed) {
        return placed;
    }

    return combo_->ArrangeIfNeeded(GetGeometry().MakeChild(
        {geometry.size.x - width, geometry.size.y}, {1, 0, 0, 1, width, 0}, {}, {}));
}

Result<void> ToolBarSplitButton::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!combo_ || hovered_.mode == BrushMode::None ||
        !(action_->IsHovered() || combo_->IsHovered())) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), hovered_.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ToolBarSplitButton::OnChildHoverChanged(Element& child) noexcept {
    Element::OnChildHoverChanged(child);
    if (hovered_.mode != BrushMode::None) {
        InvalidatePaint();
    }
}

} // namespace rocks::ui
