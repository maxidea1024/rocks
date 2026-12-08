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
                     args.text);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ActionButtonStyle& style = DefaultActionButtonStyle(args.kind);
    const Optional<VectorImageKey> icon = args.icon ? args.icon : style.icon;
    fontSize_ = args.fontSize > 0 ? args.fontSize : style.text.font.size;
    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(args.text), fontSize_);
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

    label_ = label.Value();
    icon_ = iconFrame;
    gap_ = gap.Value();
    arrow_ = arrow;
    onClicked_ = Move(args.onClicked);
    kind_ = args.kind;
    return ApplyLook();
}

Result<void> ActionButton::ApplyLook() noexcept {
    const ActionButtonStyle& style = DefaultActionButtonStyle(kind_);
    const bool text = !GetText().IsEmpty();
    gap_->SetVisibility(icon_ && text ? Visibility::HitTestInvisible : Visibility::Collapsed);
    label_->SetVisibility(text ? Visibility::HitTestInvisible : Visibility::Collapsed);
    padding_ = style.contentPadding;
    // Simple 콤보·글자 없는 Simple은 활성 테마 항목을 따른다(다른 종류의 ActionButtonStyle은 아직
    // 등록되지 않았다 — UWS3c3).
    Result<void> applied = Result<void>::Success();
    if (kind_ == ActionButtonKind::Simple && (IsCombo() || !text)) {
        if (IsCombo()) {
            // Simple 콤보는 SimpleComboButton 스타일이다(UE SActionButton
            // 18행·ModifyContentPadding).
            applied = SetStyle(FindStyle<ComboButtonStyle>(SimpleComboButtonStyleName,
                                                           DefaultSimpleComboButtonStyle())
                                   .button);
        } else {
            // 글자 없는 Simple은 아이콘 전용 스타일이다(UE SSimpleButton 34행).
            applied = SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
        }

        const float paddingY = GetStyle().normalPadding.y;
        padding_ = {ActionButtonHorizontalPadding, paddingY, ActionButtonHorizontalPadding,
                    paddingY};
    } else {
        applied = SetStyle(icon_ ? style.iconButton : style.button);
    }

    if (applied && arrow_) {
        applied = arrow_->SetStyleBrush(
            FindStyle<ComboButtonStyle>(ComboButtonStyleName, DefaultComboButtonStyle()).downArrow);
    }

    if (applied) {
        applied = SetContentPadding(padding_);
    }

    return applied;
}

Vec4 ActionButton::ContentPadding() const noexcept {
    return padding_;
}

Result<void> ActionButton::SetText(StringView text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shaped = BindPlainLabel(*label_, shaper_, Text::FromValue(text), fontSize_);
    if (!shaped) {
        return shaped;
    }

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

Frame* ActionButton::Icon() const noexcept {
    return icon_.Get();
}

TextLabel* ActionButton::Label() const noexcept {
    return label_.Get();
}

Text ActionButton::DefaultAccessibleText() const noexcept {
    return Text::FromValue(GetText());
}

void ActionButton::ApplyStyles(const UiHostServices& host) noexcept {
    MenuAnchor::ApplyStyles(host);
    if (!label_) {
        return;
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
