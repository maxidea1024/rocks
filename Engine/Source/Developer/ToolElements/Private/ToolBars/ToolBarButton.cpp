#include "ToolBarContent.h"

#include <ToolElements/ToolBars/ToolBarButton.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

// 토글 해제 이미지로 만든 버튼 스타일이다(체크 이미지는 OnPaint가 고른다). 여백은 토글 여백이다.
ButtonStyle ToggleButtonStyle(const CheckBoxStyle& toggle, const ButtonStyle& button) noexcept {
    ButtonStyle style = button;
    style.normal = toggle.uncheckedImage;
    style.hovered = toggle.uncheckedHoveredImage;
    style.pressed = toggle.uncheckedPressedImage;
    style.disabled = StyleBrush::None();
    if (!(toggle.padding == Vec4{})) {
        style.normalPadding = toggle.padding;
        style.pressedPadding = toggle.padding;
    }

    return style;
}

} // namespace

ToolBarButton::ToolBarButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Button(allocator), allocator_(allocator), shaper_(Move(shaper)), checked_(*this, false) {
}

Result<void> ToolBarButton::Initialize(InitArgs&& args) noexcept {
    if (block_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.block || !args.style || !shaper_ ||
        (args.block->kind != ToolBarBlockKind::Button &&
         args.block->kind != ToolBarBlockKind::Toggle)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ToolBarStyle& style = *args.style;
    auto content = MakeToolBarContent(allocator_, *shaper_, style,
                                      {.kind = args.kind,
                                       .icon = args.block->icon,
                                       .label = args.block->label.View(),
                                       .showLabel = args.showLabel});
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const bool toggle =
        args.block->kind == ToolBarBlockKind::Toggle || args.block->check != MenuCheckKind::None;
    toggleStyle_ = style.toggleButton;
    auto built = Construct(
        {.content = content.Value(),
         .style = toggle ? ToggleButtonStyle(style.toggleButton, style.button) : style.button,
         .horizontalAlignment = StackAlignment::Center,
         .verticalAlignment = StackAlignment::Center,
         .focusable = args.kind == ToolBarKind::Normal});
    if (!built) {
        return built;
    }

    block_ = Move(args.block);
    commands_ = Move(args.commands);
    ToolBarBlock* block = block_.Get();
    if (block->canExecute.IsBound()) {
        auto bound = BindEnabled(Delegate<bool()>::CreateLambda(
            [block]() noexcept { return block->canExecute.Execute(); }));
        if (!bound) {
            return bound;
        }
    }

    if (block->isVisible.IsBound()) {
        auto bound = BindVisibility(Delegate<Visibility()>::CreateLambda([block]() noexcept {
            return block->isVisible.Execute() ? Visibility::Visible : Visibility::Collapsed;
        }));
        if (!bound) {
            return bound;
        }
    }

    if (toggle && block->isChecked.IsBound()) {
        checked_.Assign(Delegate<bool()>::CreateLambda(
            [block]() noexcept { return block->isChecked.Execute(); }));
    }

    // 툴팁은 보일 때 만든다(바인딩이 실행 중에 바뀐다).
    return SetToolTipFactory(
        ToolTipFactory::CreateLambda([this]() noexcept { return MakeToolTipElement(); }));
}

const ToolBarBlock* ToolBarButton::Block() const noexcept {
    return block_.Get();
}

bool ToolBarButton::IsToggle() const noexcept {
    return block_ &&
           (block_->kind == ToolBarBlockKind::Toggle || block_->check != MenuCheckKind::None);
}

bool ToolBarButton::IsChecked() const noexcept {
    return IsToggle() && checked_.Get();
}

Result<void> ToolBarButton::BuildToolTipText(String& out) const noexcept {
    if (!block_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const StringView description =
        block_->toolTip.IsEmpty() ? block_->label.View() : block_->toolTip.View();
    auto appended = out.TryAppend(description);
    if (!appended || !block_->command || !commands_) {
        return appended;
    }

    const CommandInfo* info = commands_->Definitions().Find(*block_->command);
    if (!info) {
        return Result<void>::Success();
    }

    const KeyChord chord = FirstValidChord(commands_->Bindings().Chords(*info));
    if (chord == KeyChord{}) {
        return Result<void>::Success();
    }

    // UE "{ToolTipDescription} ({Keybinding})"(MultiBox.cpp 109–117행).
    appended = out.TryAppend(" (");
    if (appended) {
        appended = FormatKeyChord(chord, out);
    }

    if (appended) {
        appended = out.TryAppend(")");
    }

    return appended;
}

Result<SharedPtr<Element>> ToolBarButton::MakeToolTipElement() noexcept {
    String text(allocator_);
    auto built = BuildToolTipText(text);
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    auto label =
        MakePlainLabel(allocator_, *shaper_, text.View(), DefaultToolTipStyle().text.font.size);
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

void ToolBarButton::OnActivated() noexcept {
    Button::OnActivated();
    if (!block_) {
        return;
    }

    // 명령 토글과 버튼은 실행, Toggle 블록은 바뀔 값을 알린다(상태는 getter가 정한다).
    if (block_->kind == ToolBarBlockKind::Toggle && block_->onToggled.IsBound()) {
        block_->onToggled.Execute(!checked_.Get());
        return;
    }

    block_->execute.ExecuteIfBound();
}

AccessibleState ToolBarButton::GetAccessibleState() const noexcept {
    AccessibleState state;
    if (IsToggle()) {
        state.checked = checked_.Get() ? AccessibleCheck::Checked : AccessibleCheck::Unchecked;
    }

    return state;
}

StringView ToolBarButton::DefaultAccessibleText() const noexcept {
    // 아이콘만 보여도 이름은 라벨이다(라벨이 비면 툴팁).
    if (!block_) {
        return {};
    }

    return block_->label.IsEmpty() ? block_->toolTip.View() : block_->label.View();
}

Result<void> ToolBarButton::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!IsToggle() || !checked_.Get() || !IsEnabled() || list.IsDisabled()) {
        return Button::OnPaint(list, layer);
    }

    // 체크된 토글: 눌림 > 올림 > 보통 체크 이미지(UE SCheckBox::OnGetCheckImage).
    const StyleBrush& brush = IsPressed()       ? toggleStyle_.checkedPressedImage
                              : IsHighlighted() ? toggleStyle_.checkedHoveredImage
                                                : toggleStyle_.checkedImage;
    if (brush.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            CurrentColor(), layer);
}

} // namespace rocks::ui
