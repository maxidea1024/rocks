#include "ToolBarContent.h"

#include <ToolElements/ToolBars/ToolBarButton.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

// 명령 툴팁 서식이다(설명 + 단축키 — UE MultiBox.cpp 109–117행).
constexpr TextLiteral ToolTipWithShortcut =
    Loc("ToolElements.ToolBar.ToolTipWithShortcut", "{Description} ({Shortcut})");

// 토글 해제 이미지로 만든 버튼 스타일이다(체크 이미지는 OnPaint가 고른다). 여백은 토글 여백이다.
ButtonStyle ToggleButtonStyle(const CheckBoxStyle& toggle, const ButtonStyle& button) noexcept {
    // 여백은 토글 여백 그대로다(UE SCheckBox Padding — 0이어도 대체하지 않고 눌림 이동도 없다).
    ButtonStyle style = button;
    style.normal = toggle.uncheckedImage;
    style.hovered = toggle.uncheckedHoveredImage;
    style.pressed = toggle.uncheckedPressedImage;
    style.disabled = StyleBrush::None();
    style.normalPadding = toggle.padding;
    style.pressedPadding = toggle.padding;
    return style;
}

} // namespace

ToolBarButton::ToolBarButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Button(allocator), allocator_(allocator), shaper_(Move(shaper)), checked_(*this, false),
      label_(*this), icon_(*this), overlay_(*this) {
}

Result<void> ToolBarButton::Initialize(InitArgs&& args) noexcept {
    if (block_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.block || !args.style || !shaper_ ||
        (args.block->kind != ToolBarBlockKind::Button &&
         args.block->kind != ToolBarBlockKind::Toggle && !args.block->split)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ToolBarStyle& style = *args.style;
    const bool split = args.block->split;
    args.showLabel = args.showLabel && !split;
    SharedPtr<TextLabel> label;
    SharedPtr<Frame> icon;
    SharedPtr<Frame> overlay;
    const bool hasLiveOverlay = args.block->liveOverlay.IsBound();
    auto content = MakeToolBarContent(allocator_, shaper_, style,
                                      {.kind = args.kind,
                                       .icon = args.block->icon,
                                       .overlayIcon = args.block->overlayIcon,
                                       .overlayColor = args.block->overlayColor,
                                       .label = split ? Text() : args.block->label.Clone(),
                                       .showLabel = args.showLabel,
                                       .madeLabel = &label,
                                       .madeIcon = &icon,
                                       .madeOverlay = hasLiveOverlay ? &overlay : nullptr});
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    const bool toggle =
        args.block->kind == ToolBarBlockKind::Toggle || args.block->check != MenuCheckKind::None;
    toggleLook_ = toggle || split;
    toggleStyle_ = split && style.splitToggleButton ? *style.splitToggleButton : style.toggleButton;
    auto built = Construct(
        {.content = content.Value(),
         .style = toggleLook_ ? ToggleButtonStyle(toggleStyle_, style.button) : style.button,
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

    if (block->isVisible.IsBound() && !split) {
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

    if (args.showLabel && block->liveLabel.IsBound()) {
        label_.Bind(Move(label), shaper_, style.label.font.size,
                    Delegate<Text()>::CreateLambda(
                        [block]() noexcept { return block->liveLabel.Execute(); }));
    }

    if (block->liveIcon.IsBound()) {
        icon_.Bind(Move(icon), Vec2{style.iconSize, style.iconSize}, block->icon,
                   Delegate<VectorImageKey()>::CreateLambda(
                       [block]() noexcept { return block->ShownIcon(); }));
    }

    if (hasLiveOverlay) {
        overlay_.Bind(Move(overlay), Vec2{style.iconSize, style.iconSize},
                      Delegate<ToolBarOverlay()>::CreateLambda(
                          [block]() noexcept { return block->ShownOverlay(); }));
    }

    // 툴팁은 보일 때 만든다(바인딩이 실행 중에 바뀐다). 설명도 명령도 없으면 툴팁이 없다(UE와
    // 같다).
    if (block->toolTip.IsEmpty() && !block->command) {
        return Result<void>::Success();
    }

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

Result<Text> ToolBarButton::BuildToolTipText() const noexcept {
    if (!block_) {
        return Result<Text>::Failure(ErrorCode::NotReady);
    }

    // 설명은 동작이 말하는 지금 글이고, 없으면 블록 툴팁이다(명령이면 명령 설명 — UE ToolTip 속성,
    // 라벨로 대체하지 않는다).
    const Text described = block_->describe.IsBound() ? block_->describe.Execute() : Text();
    const Text& source = described.IsEmpty() ? block_->toolTip : described;
    const CommandInfo* info =
        block_->command && commands_ ? commands_->Definitions().Find(*block_->command) : nullptr;
    const KeyChord chord = info ? FirstValidChord(commands_->Bindings().Chords(*info)) : KeyChord{};
    if (chord == KeyChord{}) {
        return Result<Text>::Success(BlankIfEmpty(source));
    }

    // UE "{ToolTipDescription} ({Keybinding})"(MultiBox.cpp 109–117행). 단축키 글자도 수정키·키
    // 이름 Text라 툴팁 창의 언어로 풀린다(Docs/Design/Localization 8.5절 LZ3k3b).
    auto shortcut = KeyChordText(chord);
    if (!shortcut) {
        return Result<Text>::Failure(shortcut.Error());
    }

    const Text description = BlankIfEmpty(source);
    if (!shortcut.Value().IsValid() || !description.IsValid()) {
        return Result<Text>::Failure(ErrorCode::OutOfMemory);
    }

    Text formatted =
        ToolTipWithShortcut.Format({{"Description", description}, {"Shortcut", shortcut.Value()}});
    if (!formatted.IsValid()) {
        return Result<Text>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<Text>::Success(Move(formatted));
}

Result<SharedPtr<Element>> ToolBarButton::MakeToolTipElement() noexcept {
    auto text = BuildToolTipText();
    if (!text) {
        return Result<SharedPtr<Element>>::Failure(text.Error());
    }

    auto label = MakePlainLabel(allocator_, shaper_, text.Value(), ToolTipTextSize(*this));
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

AccessibleActions ToolBarButton::GetAccessibleActions() const noexcept {
    return AccessibleActions(IsToggle() ? AccessibleAction::Toggle : AccessibleAction::Invoke);
}

Text ToolBarButton::DefaultAccessibleText() const noexcept {
    // 아이콘만 보여도 이름은 라벨이다(라벨이 비면 툴팁).
    if (!block_) {
        return Text();
    }

    // 분할 콤보의 글은 오른쪽 콤보의 값이라 이름이 아니다.
    Text shown = block_->split ? block_->menuLabel.Clone() : block_->ShownLabel();
    return shown.IsEmpty() ? block_->toolTip.Clone() : Move(shown);
}

ColorRef ToolBarButton::GetForegroundColor() const noexcept {
    if (!toggleLook_ || !IsEnabled()) {
        return Button::GetForegroundColor();
    }

    // 토글 전경색은 체크 스타일 값이다(UE SCheckBox::OnGetForegroundColor — 체크·해제 × 눌림·올림).
    if (checked_.Get()) {
        return IsPressed()       ? toggleStyle_.checkedPressedForeground
               : IsHighlighted() ? toggleStyle_.checkedHoveredForeground
                                 : toggleStyle_.checkedForeground;
    }

    return IsPressed()       ? toggleStyle_.pressedForeground
           : IsHighlighted() ? toggleStyle_.hoveredForeground
                             : toggleStyle_.foreground;
}

Result<void> ToolBarButton::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!IsToggle() || !checked_.Get()) {
        return Button::OnPaint(list, layer);
    }

    // 체크된 토글: 눌림 > 올림 > 보통 체크 이미지(UE SCheckBox::OnGetCheckImage — 비활성이어도 체크
    // 이미지를 쓰고 비활성 효과는 PaintList가 덧씌운다).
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
