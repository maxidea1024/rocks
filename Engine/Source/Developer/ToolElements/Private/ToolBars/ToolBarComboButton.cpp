#include "ToolBarContent.h"

#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

ToolBarComboButton::ToolBarComboButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)), label_(*this),
      icon_(*this) {
    OpenOnMousePress();
}

Result<void> ToolBarComboButton::Initialize(InitArgs&& args) noexcept {
    if (block_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.block || !args.style || !shaper_ ||
        args.block->kind != ToolBarBlockKind::ComboButton) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ToolBarStyle& style = *args.style;
    const ComboButtonStyle& combo = args.comboStyle ? *args.comboStyle : style.comboButton;
    const bool split = args.block->split;
    SharedPtr<TextLabel> label;
    SharedPtr<Frame> icon;
    auto content = MakeToolBarContent(allocator_, shaper_, style,
                                      {.kind = args.kind,
                                       .icon = split ? VectorImageKey{} : args.block->icon,
                                       .overlayIcon = args.block->overlayIcon,
                                       .overlayColor = args.block->overlayColor,
                                       .label = args.block->label.Clone(),
                                       .showLabel = args.showLabel,
                                       .bareLabel = split,
                                       .iconSize = args.iconSize,
                                       .madeLabel = &label,
                                       .madeIcon = &icon});
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!content || !row) {
        return Result<void>::Failure(!content ? content.Error() : ErrorCode::OutOfMemory);
    }

    // 아래 화살표(콤보 스타일 downArrow, 여백 downArrowPadding)를 오른쪽에 둔다.
    SharedPtr<Frame> arrow;
    if (args.hasDownArrow && combo.downArrow.mode != BrushMode::None) {
        auto image = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto holder = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!image || !holder || !image.Value()->SetStyleBrush(combo.downArrow) ||
            !holder.Value()->SetStyleBrush(StyleBrush::None()) ||
            !holder.Value()->SetPadding(combo.downArrowPadding) ||
            !holder.Value()->TryAddChild(image.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        image.Value()->SetDesiredSize(combo.downArrow.imageSize);
        holder.Value()->SetVisibility(Visibility::HitTestInvisible);
        arrow = holder.Value();
    }

    StackPanel::SlotArgs slots[2] = {{.align = StackAlignment::Center, .content = content.Value()},
                                     {.align = StackAlignment::Center, .content = arrow}};
    auto built =
        row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, arrow ? 2u : 1u)});
    if (built) {
        accessibleName_ = Move(args.accessibleName);
    }

    // 스타일·여백은 Construct 뒤에 준다(MenuAnchor::Construct가 버튼 값을 다시 정한다).
    if (built) {
        built = Construct(
            {.content = row.Value(),
             .makeMenu = MenuFactory::CreateLambda([this]() noexcept { return MakeMenu(); })});
    }

    if (built) {
        built = SetStyle(combo.button);
    }

    if (built) {
        built = SetContentPadding(combo.contentPadding);
        SetContentAlignment(StackAlignment::Center, StackAlignment::Center);
    }

    if (!built) {
        return built;
    }

    SetFocusable(args.focusable);
    block_ = Move(args.block);
    // 켜짐은 블록의 canExecute다(Docs/Design/RocksStrata 44.4.1 1 — Play Options는 Tryout 중 꺼짐,
    // UE 콤보 블록의 FUIAction CanExecute).
    ToolBarBlock* block = block_.Get();
    if (block->canExecute.IsBound()) {
        auto bound = BindEnabled(Delegate<bool()>::CreateLambda(
            [block]() noexcept { return block->canExecute.Execute(); }));
        if (!bound) {
            return bound;
        }
    }

    if (block->isVisible.IsBound() && !split) {
        auto bound = BindVisibility(Delegate<Visibility()>::CreateLambda([block]() noexcept {
            return block->isVisible.Execute() ? Visibility::Visible : Visibility::Collapsed;
        }));
        if (!bound) {
            return bound;
        }
    }

    if (args.showLabel && block->liveLabel.IsBound()) {
        label_.Bind(Move(label), shaper_, style.label.font.size,
                    Delegate<Text()>::CreateLambda(
                        [block]() noexcept { return block->liveLabel.Execute(); }));
    }

    if (icon && block->liveIcon.IsBound()) {
        const float side = args.iconSize ? *args.iconSize : style.iconSize;
        icon_.Bind(Move(icon), Vec2{side, side}, block->icon,
                   Delegate<VectorImageKey()>::CreateLambda(
                       [block]() noexcept { return block->ShownIcon(); }));
    }

    // 설명이 없으면 툴팁이 없다(UE와 같다 — 라벨로 대체하지 않는다).
    if (block_->toolTip.IsEmpty()) {
        return Result<void>::Success();
    }

    return SetToolTipFactory(
        ToolTipFactory::CreateLambda([this]() noexcept { return MakeToolTipElement(); }));
}

const ToolBarBlock* ToolBarComboButton::Block() const noexcept {
    return block_.Get();
}

Result<SharedPtr<Element>> ToolBarComboButton::MakeMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *this);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), this);
    if (block_ && block_->fill && block_->fill->IsBound()) {
        auto filled = block_->fill->Execute(menu);
        if (!filled) {
            return Result<SharedPtr<Element>>::Failure(filled.Error());
        }
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

Result<SharedPtr<Element>> ToolBarComboButton::MakeToolTipElement() noexcept {
    if (!block_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    const Text described = block_->describe.IsBound() ? block_->describe.Execute() : Text();
    auto label =
        MakePlainLabel(allocator_, shaper_, described.IsEmpty() ? block_->toolTip : described,
                       ToolTipTextSize(*this));
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto constructed = tip.Value()->Construct({.text = label.Value()});
    if (!constructed) {
        return Result<SharedPtr<Element>>::Failure(constructed.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

AccessibleRole ToolBarComboButton::GetAccessibleRole() const noexcept {
    return AccessibleRole::ComboBox;
}

AccessibleState ToolBarComboButton::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.expanded = IsOpen();
    return state;
}

Text ToolBarComboButton::DefaultAccessibleText() const noexcept {
    if (!accessibleName_.IsEmpty()) {
        return accessibleName_.Clone();
    }

    if (!block_) {
        return Text();
    }

    // 값을 보이는 콤보(살아 있는 글)는 메뉴 이름으로 읽는다.
    if (!block_->menuLabel.IsEmpty() && (block_->label.IsEmpty() || block_->liveLabel.IsBound())) {
        return block_->menuLabel.Clone();
    }

    return (block_->label.IsEmpty() ? block_->toolTip : block_->label).Clone();
}

ColorRef ToolBarComboButton::GetForegroundColor() const noexcept {
    return IsEnabled() && IsOpen() ? GetStyle().hoveredForeground
                                   : MenuAnchor::GetForegroundColor();
}

} // namespace rocks::ui
