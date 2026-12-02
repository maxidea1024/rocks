#include "../Text/PlainLabel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ActionButton.h>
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
                     args.text);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ActionButtonStyle& style = DefaultActionButtonStyle(args.kind);
    const Optional<VectorImageKey> icon = args.icon ? args.icon : style.icon;
    fontSize_ = args.fontSize > 0 ? args.fontSize : style.text.font.size;
    auto label = MakePlainLabel(allocator_, *shaper_, args.text, fontSize_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!label || !row) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(args.text.IsEmpty() ? Visibility::Collapsed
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
        if (!made || !made.Value()->SetStyleBrush(DefaultComboButtonStyle().downArrow)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        made.Value()->SetDesiredSize(icons::Icon16);
        arrow = made.Value();
    }

    // 글자 앞 간격은 아이콘이 있을 때만 3이다(UE IconTextPadding).
    StackSlot textSlot = Auto;
    textSlot.before = icon && !args.text.IsEmpty() ? ActionButtonIconLabelSpacing : 0.0f;
    StackPanel::SlotArgs slots[3] = {
        {.align = StackAlignment::Center, .content = lead},
        {.size = textSlot, .align = StackAlignment::Center, .content = label.Value()},
        {.align = StackAlignment::Center, .content = arrow}};
    const usize slotCount = arrow ? 3u : 2u;
    auto built =
        row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, slotCount)});
    if (built) {
        // Simple은 글자가 없으면 아이콘 전용 스타일이다(UE SSimpleButton 34행).
        const bool iconOnlySimple = args.kind == ActionButtonKind::Simple && args.text.IsEmpty();
        const ButtonStyle& button = iconOnlySimple ? SimpleButtonStyle()
                                    : icon         ? style.iconButton
                                                   : style.button;
        built = SetStyle(button);
    }

    if (built) {
        built = SetContentPadding(style.contentPadding);
    }

    if (built) {
        SetContentAlignment(style.horizontalAlignment, StackAlignment::Center);
        built = Construct({.content = row.Value(), .makeMenu = Move(args.makeMenu)});
    }

    if (!built) {
        return built;
    }

    label_ = label.Value();
    icon_ = iconFrame;
    onClicked_ = Move(args.onClicked);
    kind_ = args.kind;
    return Result<void>::Success();
}

Result<void> ActionButton::SetText(StringView text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shaped = ShapePlainLabel(allocator_, *shaper_, *label_, text, fontSize_);
    if (shaped) {
        label_->SetVisibility(text.IsEmpty() ? Visibility::Collapsed
                                             : Visibility::HitTestInvisible);
    }

    return shaped;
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

Frame* ActionButton::Icon() const noexcept {
    return icon_.Get();
}

TextLabel* ActionButton::Label() const noexcept {
    return label_.Get();
}

StringView ActionButton::DefaultAccessibleText() const noexcept {
    return GetText();
}

void ActionButton::OnActivated() noexcept {
    if (onClicked_) {
        onClicked_.Execute();
        return;
    }

    MenuAnchor::OnActivated();
}

} // namespace rocks::ui
