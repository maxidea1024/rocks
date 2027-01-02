#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogActionButton{"UiFramework.ActionButton"};

StyleBrush IconBrush(VectorImageKey icon, Optional<ThemeSlot> tint) noexcept {
    const Vec2 size{ActionButtonIconHeight, ActionButtonIconHeight};
    return tint ? StyleBrush::Svg(icon, size, *tint) : StyleBrush::SvgForeground(icon, size);
}

} // namespace

ActionButton::ActionButton(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

ActionButton::~ActionButton() noexcept = default;

Result<void> ActionButton::Initialize(Args&& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!args.onClicked && !args.makeMenu) {
        Log::Warning(LogActionButton,
                     "The action button '{Text}' has neither a click callback nor a menu",
                     args.text.SourcePattern());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool combo = !args.onClicked.IsBound();
    const ActionButtonStyle& style = FindStyle<ActionButtonStyle>(
        ActionButtonStyleKey(args.kind, combo), DefaultActionButtonStyle(args.kind, combo));
    const Optional<VectorImageKey> icon = args.icon ? args.icon : style.icon;
    fontSizeFromArgs_ = args.fontSize > 0;
    fontSize_ = fontSizeFromArgs_ ? args.fontSize : style.text.font.size;
    Text text = BlankIfEmpty(args.text);
    auto label = MakePlainLabel(allocator_, shaper_, text, fontSize_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!label || !row) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(text.IsEmpty() ? Visibility::Collapsed
                                                : Visibility::HitTestInvisible);
    // 아이콘이 없으면 0×16 빈칸으로 높이를 지킨다(UE MakeButtonContent의 SSpacer).
    SharedPtr<Element> lead;
    SharedPtr<Frame> iconFrame;
    if (icon) {
        auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto set = made.Value()->SetStyleBrush(IconBrush(*icon, style.iconTint));
        if (!set) {
            return set;
        }

        made.Value()->SetDesiredSize({ActionButtonIconHeight, ActionButtonIconHeight});
        made.Value()->SetVisibility(Visibility::HitTestInvisible);
        iconFrame = made.Value();
        lead = iconFrame;
    } else {
        auto spacer = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
        if (!spacer || !spacer.Value()->SetWidthOverride(0) ||
            !spacer.Value()->SetHeightOverride(ActionButtonIconHeight)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        lead = spacer.Value();
    }

    SharedPtr<Frame> arrow;
    if (args.hasDownArrow) {
        auto made = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        // 화살표 brush는 ApplyLook이 활성 "ComboButton"에서 넣는다.
        if (!made) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        made.Value()->SetDesiredSize(icons::Icon16);
        arrow = made.Value();
    }

    // 아이콘·글자 사이 3 px 빈칸이다(UE IconTextPadding — 아이콘과 글자가 둘 다 있을 때만 보인다).
    auto gap = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    if (!gap || !gap.Value()->SetWidthOverride(ActionButtonIconLabelSpacing) ||
        !gap.Value()->SetHeightOverride(0)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StackPanel::SlotArgs slots[4] = {{.align = StackAlignment::Center, .content = lead},
                                     {.align = StackAlignment::Center, .content = gap.Value()},
                                     {.align = StackAlignment::Center, .content = label.Value()},
                                     {.align = StackAlignment::Center, .content = arrow}};
    const usize slotCount = arrow ? 4u : 3u;
    auto built =
        row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, slotCount)});
    if (built) {
        SetContentAlignment(style.horizontalAlignment, StackAlignment::Center);
        built = Construct({.content = row.Value(), .makeMenu = Move(args.makeMenu)});
    }

    if (!built) {
        return built;
    }

    // 콤보는 누를 때 연다. 누름 모드는 Button 기본(누른 채 벗어나면 취소)이다(20.15절).
    if (combo) {
        OpenOnMousePress();
    }

    label_ = label.Value();
    icon_ = iconFrame;
    gap_ = gap.Value();
    arrow_ = arrow;
    argIcon_ = args.icon;
    text_ = Move(text);
    onClicked_ = Move(args.onClicked);
    kind_ = args.kind;
    return ApplyLook();
}

const ActionButtonStyle& ActionButton::LookStyle() const noexcept {
    const bool combo = IsCombo();
    return FindStyle<ActionButtonStyle>(ActionButtonStyleKey(kind_, combo),
                                        DefaultActionButtonStyle(kind_, combo));
}

Result<void> ActionButton::ApplyLook() noexcept {
    const ActionButtonStyle& style = LookStyle();
    const bool text = !GetText().IsEmpty();
    gap_->SetVisibility(icon_ && text ? Visibility::HitTestInvisible : Visibility::Collapsed);
    label_->SetVisibility(text ? Visibility::HitTestInvisible : Visibility::Collapsed);
    // 글자 없는 Simple은 아이콘 전용 단추이고 세로 여백은 그 단추에서 읽는다(UE SSimpleButton
    // 34행·ModifyContentPadding). Simple 콤보는 "SimpleComboButton" 항목이다(UE SActionButton
    // 18행).
    const bool textless = !text && style.textlessButton;
    const ButtonStyle& button = textless ? *style.textlessButton
                                : icon_  ? style.iconButton
                                         : style.button;
    padding_ = IsCombo() ? style.comboContentPadding : style.contentPadding;
    if (textless) {
        padding_.y = button.normalPadding.y;
        padding_.w = button.normalPadding.y;
    }

    SetContentAlignment(style.horizontalAlignment, StackAlignment::Center);
    auto applied = SetStyle(button);
    if (applied && arrow_) {
        applied = arrow_->SetStyleBrush(style.comboButton.downArrow);
    }

    // 인자 아이콘이 없으면 종류 항목 아이콘이다(tint는 항목 값).
    const Optional<VectorImageKey> icon = argIcon_ ? argIcon_ : style.icon;
    if (applied && icon_ && icon) {
        applied = icon_->SetStyleBrush(IconBrush(*icon, style.iconTint));
    }

    if (applied) {
        applied = SetContentPadding(padding_);
    }

    return applied;
}

Vec4 ActionButton::ContentPadding() const noexcept {
    return padding_;
}

Result<void> ActionButton::SetText(const Text& text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Text next = BlankIfEmpty(text);
    auto shaped = BindPlainLabel(*label_, shaper_, next, fontSize_);
    if (!shaped) {
        return shaped;
    }

    text_ = Move(next);
    return ApplyLook();
}

Result<void> ActionButton::SetIcon(VectorImageKey icon) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!icon_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    argIcon_ = icon;
    return ApplyLook();
}

StringView ActionButton::GetText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

ActionButtonKind ActionButton::Kind() const noexcept {
    return kind_;
}

bool ActionButton::IsCombo() const noexcept {
    return !onClicked_.IsBound();
}

void ActionButton::SetOnClicked(Delegate<void()>&& callback) noexcept {
    onClicked_ = Move(callback);
    if (!label_) {
        return;
    }

    if (auto looked = ApplyLook(); !looked) {
        Log::Warning(LogActionButton, "The action button style could not be applied: {Error}",
                     ErrorCodeName(looked.Error()));
    }
}

Frame* ActionButton::Icon() const noexcept {
    return icon_.Get();
}

Frame* ActionButton::DownArrow() const noexcept {
    return arrow_.Get();
}

TextLabel* ActionButton::Label() const noexcept {
    return label_.Get();
}

Text ActionButton::DefaultAccessibleText() const noexcept {
    return text_.Clone();
}

AccessibleActions ActionButton::GetAccessibleActions() const noexcept {
    return IsCombo() ? MenuAnchor::GetAccessibleActions() : Button::GetAccessibleActions();
}

void ActionButton::ApplyStyles(const UiHostServices& host) noexcept {
    MenuAnchor::ApplyStyles(host);
    if (!label_) {
        return;
    }

    // 글자 크기를 인자로 주지 않았으면 종류 항목 크기를 따른다(바뀔 때만 다시 모양을 잡는다).
    const float size = LookStyle().text.font.size;
    if (!fontSizeFromArgs_ && size != fontSize_) {
        if (auto shaped = BindPlainLabel(*label_, shaper_, text_, size); shaped) {
            fontSize_ = size;
        } else {
            Log::Warning(LogActionButton, "The action button text could not be reshaped: {Error}",
                         ErrorCodeName(shaped.Error()));
        }
    }

    if (auto looked = ApplyLook(); !looked) {
        Log::Warning(LogActionButton, "The action button theme style could not be applied: {Error}",
                     ErrorCodeName(looked.Error()));
    }
}

void ActionButton::OnActivated() noexcept {
    if (onClicked_) {
        onClicked_.Execute();
        return;
    }

    MenuAnchor::OnActivated();
}

} // namespace rocks::ui
