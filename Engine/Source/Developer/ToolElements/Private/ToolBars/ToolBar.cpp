#include "ToolBarContent.h"

#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <ToolElements/ToolBars/ToolBarSeparator.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

// 넘침 버튼 접근 이름이다(Docs/Design/UiToolkit 32.4절).
constexpr StringView OverflowAccessibleName = "More";

// 좌우만 남긴 여백이다(UE EMultiBlockLocation::ToHorizontalMargin — 버튼 칸).
Vec4 HorizontalOnly(Vec4 padding) noexcept {
    return {padding.x, 0.0f, padding.z, 0.0f};
}

// 블록 실행 delegate다(넘침 메뉴 항목 — 블록을 공유 소유해 메뉴가 툴바보다 오래 살아도 안전하다).
Delegate<void()> BlockExecute(const SharedPtr<ToolBarBlock>& block) noexcept {
    return Delegate<void()>::CreateLambda([block]() noexcept {
        if (block->kind == ToolBarBlockKind::Toggle && block->onToggled.IsBound()) {
            const bool checked = block->isChecked.IsBound() && block->isChecked.Execute();
            block->onToggled.Execute(!checked);
            return;
        }

        block->execute.ExecuteIfBound();
    });
}

} // namespace

ToolBar::ToolBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), blocks_(allocator) {
}

Result<void> ToolBar::Initialize(InitArgs&& args) noexcept {
    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.blocks || !shaper_ ||
        (args.noIndent && !args.noIndent->IsEmpty() &&
         args.noIndent->Size() != args.blocks->Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    kind_ = args.kind;
    style_ = args.style;
    labelVisibility_ = args.labelVisibility;
    commands_ = Move(args.commands);
    auto row = SharedPtr<ClippingRow>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    row_ = row.Value();
    for (usize i = 0; i < args.blocks->Size(); ++i) {
        const SharedPtr<ToolBarBlock>& block = (*args.blocks)[i];
        const bool noIndent = args.noIndent && !args.noIndent->IsEmpty() && (*args.noIndent)[i];
        auto element = MakeBlockElement(block, noIndent);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        auto added = row_->TryAddItem(element.Value());
        if (added) {
            added = blocks_.TryPushBack(block);
        }

        if (!added) {
            return added;
        }
    }

    args.blocks->Clear();
    auto overflow = MakeOverflowButton();
    if (!overflow) {
        return overflow;
    }

    return Element::TryAddChild(row_);
}

Result<SharedPtr<Element>> ToolBar::MakeBlockElement(const SharedPtr<ToolBarBlock>& block,
                                                     bool noIndent) noexcept {
    using ElementResult = Result<SharedPtr<Element>>;
    const bool showLabel =
        ResolveToolBarLabelVisibility(labelVisibility_, style_, block->label.View());
    switch (block->kind) {
    case ToolBarBlockKind::Button:
    case ToolBarBlockKind::Toggle: {
        auto button = SharedPtr<ToolBarButton>::TryMake(allocator_, allocator_, shaper_);
        if (!button) {
            return ElementResult::Failure(button.Error());
        }

        auto made = button.Value()->Initialize({.block = block,
                                                .kind = kind_,
                                                .style = &style_,
                                                .showLabel = showLabel,
                                                .commands = commands_});
        if (made) {
            made =
                button.Value()->SetSlotPlacement({.padding = HorizontalOnly(style_.buttonPadding)});
        }

        return made ? ElementResult::Success(button.Value()) : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::ComboButton: {
        auto combo = SharedPtr<ToolBarComboButton>::TryMake(allocator_, allocator_, shaper_);
        if (!combo) {
            return ElementResult::Failure(combo.Error());
        }

        auto made = combo.Value()->Initialize({.block = block,
                                               .kind = kind_,
                                               .style = &style_,
                                               .showLabel = showLabel,
                                               .focusable = kind_ == ToolBarKind::Normal});
        if (made) {
            made = combo.Value()->SetSlotPlacement({.padding = style_.comboButtonPadding});
        }

        return made ? ElementResult::Success(combo.Value()) : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::Separator: {
        auto separator = SharedPtr<ToolBarSeparator>::TryMake(allocator_, allocator_);
        if (!separator) {
            return ElementResult::Failure(separator.Error());
        }

        auto made = separator.Value()->SetStyle(style_);
        return made ? ElementResult::Success(separator.Value())
                    : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::Widget: {
        if (!block->widget || !block->widget->IsBound()) {
            return ElementResult::Failure(ErrorCode::InvalidArgument);
        }

        auto widget = block->widget->Execute(allocator_);
        if (!widget || !widget.Value()) {
            return ElementResult::Failure(widget ? ErrorCode::InvalidArgument : widget.Error());
        }

        // 위젯 칸 여백이다(UE SWidgetBlock 106행 — bNoIndent면 BlockPadding, 아니면 Indented).
        auto made = widget.Value()->SetSlotPlacement(
            {.padding = noIndent ? style_.blockPadding : style_.indentedBlockPadding});
        return made ? ElementResult::Success(widget.Value()) : ElementResult::Failure(made.Error());
    }
    }

    return ElementResult::Failure(ErrorCode::InvalidArgument);
}

Result<void> ToolBar::MakeOverflowButton() noexcept {
    auto block = SharedPtr<ToolBarBlock>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<ToolBarComboButton>::TryMake(allocator_, allocator_, shaper_);
    if (!block || !combo) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ToolBarBlock& data = *block.Value();
    data.kind = ToolBarBlockKind::ComboButton;
    data.icon = style_.wrapButton.expandBrush.vectorImage;
    auto filled = data.toolTip.TryAssign(ToolBarWrapButtonToolTip);
    if (!filled) {
        return filled;
    }

    auto fill = SharedPtr<MenuFill>::TryMake(
        allocator_, MenuFill::CreateLambda(
                        [this](MenuBuilder& menu) noexcept { return FillOverflowMenu(menu); }));
    if (!fill) {
        return Result<void>::Failure(fill.Error());
    }

    data.fill = fill.Value();
    const ComboButtonStyle* comboStyle =
        style_.wrapButton.comboButton ? &*style_.wrapButton.comboButton : &style_.comboButton;
    auto made = combo.Value()->Initialize({.block = block.Value(),
                                           .kind = kind_,
                                           .style = &style_,
                                           .comboStyle = comboStyle,
                                           .showLabel = false,
                                           .hasDownArrow = style_.wrapButton.hasDownArrow,
                                           .focusable = true,
                                           .iconSize = style_.wrapButton.expandBrush.imageSize.x,
                                           .accessibleName = OverflowAccessibleName});
    if (!made) {
        return made;
    }

    overflow_ = combo.Value();
    return row_->SetOverflowButton(overflow_, style_.wrapButton.padding);
}

ToolBarKind ToolBar::Kind() const noexcept {
    return kind_;
}

const ToolBarStyle& ToolBar::Style() const noexcept {
    return style_;
}

usize ToolBar::BlockCount() const noexcept {
    return blocks_.Size();
}

const ToolBarBlock* ToolBar::BlockAt(usize index) const noexcept {
    return index < blocks_.Size() ? blocks_[index].Get() : nullptr;
}

Element* ToolBar::BlockElement(usize index) const noexcept {
    return row_ ? row_->ItemAt(index) : nullptr;
}

bool ToolBar::IsBlockClipped(usize index) const noexcept {
    return row_ && row_->IsClipped(index);
}

bool ToolBar::IsOverflowing() const noexcept {
    return row_ && row_->IsOverflowing();
}

ToolBarComboButton* ToolBar::OverflowButton() const noexcept {
    return overflow_.Get();
}

Result<void> ToolBar::FillOverflowMenu(MenuBuilder& menu) const noexcept {
    for (usize i = 0; i < blocks_.Size(); ++i) {
        if (!IsBlockClipped(i)) {
            continue;
        }

        const SharedPtr<ToolBarBlock>& block = blocks_[i];
        // 보이기 묶음으로 숨은 블록은 넘침 메뉴에도 넣지 않는다.
        if (block->isVisible.IsBound() && !block->isVisible.Execute()) {
            continue;
        }

        switch (block->kind) {
        case ToolBarBlockKind::Separator:
            menu.AddSeparator();
            break;
        case ToolBarBlockKind::ComboButton:
            menu.AddSubMenu(block->label.View(),
                            MenuFill::CreateLambda([fill = block->fill](MenuBuilder& sub) noexcept {
                                return fill && fill->IsBound() ? fill->Execute(sub)
                                                               : Result<void>::Success();
                            }));
            break;
        case ToolBarBlockKind::Widget: {
            auto widget = block->widget && block->widget->IsBound()
                              ? block->widget->Execute(allocator_)
                              : Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
            if (!widget) {
                return Result<void>::Failure(widget.Error());
            }

            menu.AddWidget(block->label.View(), widget.Value());
            break;
        }
        case ToolBarBlockKind::Button:
        case ToolBarBlockKind::Toggle: {
            if (block->command && commands_) {
                menu.AddCommand(*block->command, *commands_, block->check, block->icon);
                break;
            }

            SharedPtr<ToolBarBlock> shared = block;
            MenuAction action{
                .execute = BlockExecute(shared),
                .canExecute = Delegate<bool()>::CreateLambda([shared]() noexcept {
                    return !shared->canExecute.IsBound() || shared->canExecute.Execute();
                }),
                .isChecked = Delegate<bool()>::CreateLambda([shared]() noexcept {
                    return shared->isChecked.IsBound() && shared->isChecked.Execute();
                }),
                .check =
                    block->kind == ToolBarBlockKind::Toggle ? MenuCheckKind::Check : block->check,
                .icon = block->icon,
                .toolTip = block->toolTip.View()};
            menu.AddEntry(block->label.View(), Move(action));
            break;
        }
        }
    }

    return Result<void>::Success();
}

usize ToolBar::NextFocusableBlock(usize from, int32 step) const noexcept {
    const usize count = blocks_.Size();
    usize index = from;
    for (usize tried = 0; tried + 1 < count; ++tried) {
        if (step > 0) {
            if (index + 1 >= count) {
                return IndexNone;
            }

            ++index;
        } else {
            if (index == 0) {
                return IndexNone;
            }

            --index;
        }

        Element* element = BlockElement(index);
        if (!element || IsBlockClipped(index) || !element->SupportsKeyboardFocus() ||
            !element->IsEnabled() || element->GetVisibility() == Visibility::Collapsed ||
            element->GetVisibility() == Visibility::Hidden) {
            continue;
        }

        return index;
    }

    return IndexNone;
}

bool ToolBar::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                KeyChord chord) noexcept {
    const bool up = event.key == input::Key::Up;
    const bool down = event.key == input::Key::Down;
    Application* app = Application::Find(*this);
    if (event.type != input::InputEventType::KeyDown || (!up && !down) || !app) {
        return Element::OnPreviewKeyChord(user, event, chord);
    }

    // ↑·↓는 이전·다음 블록이다(UE SMultiBoxWidget::OnKeyDown, MultiBox.cpp 1887–1900행). 초점이
    // 블록 안에 있을 때만 받는다(열린 콤보 메뉴 안이면 메뉴가 받는다).
    const auto focus = app->GetFocus(user);
    for (usize i = 0; focus && i < blocks_.Size(); ++i) {
        Element* element = BlockElement(i);
        if (!element || !focus->IsWithin(*element)) {
            continue;
        }

        const usize next = NextFocusableBlock(i, up ? -1 : 1);
        if (next != IndexNone) {
            (void)app->SetFocus(user, *BlockElement(next), FocusCause::Navigation);
        }

        return true;
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

AccessibleRole ToolBar::GetAccessibleRole() const noexcept {
    return AccessibleRole::Toolbar;
}

Vec2 ToolBar::ComputeDesiredSize(float) const noexcept {
    const Vec2 inner = row_ ? row_->GetDesiredSize() : Vec2{};
    return {inner.x + style_.backgroundPadding.x + style_.backgroundPadding.z,
            inner.y + style_.backgroundPadding.y + style_.backgroundPadding.w};
}

Result<void> ToolBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!row_) {
        return Result<void>::Success();
    }

    const Vec4 padding = style_.backgroundPadding;
    const Vec2 inner{math::Max(0.0f, geometry.size.x - padding.x - padding.z),
                     math::Max(0.0f, geometry.size.y - padding.y - padding.w)};
    return row_->ArrangeIfNeeded(
        GetGeometry().MakeChild(inner, {1, 0, 0, 1, padding.x, padding.y}, {}, {}));
}

Result<void> ToolBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (style_.background.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(),
                            style_.background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
