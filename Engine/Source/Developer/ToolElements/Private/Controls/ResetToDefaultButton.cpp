#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogResetToDefault{"ToolElements.ResetToDefaultButton"};
constexpr Vec2 ResetIconExtent{ResetToDefaultIconSize, ResetToDefaultIconSize};

} // namespace

ResetToDefaultButton::ResetToDefaultButton(Allocator& allocator,
                                           SharedPtr<TextShaper> shaper) noexcept
    : Button(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

Result<void> ResetToDefaultButton::Initialize() noexcept {
    if (icon_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    icon.Value()->SetDesiredSize(ResetIconExtent);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    // UE SResetToDefaultPropertyEditor: SimpleButton, ContentPadding 0, IsFocusable false.
    // 바탕·전경색은 활성 "SimpleButton"을 따르고 여백은 0이다.
    auto built = Construct({.content = icon.Value(),
                            .horizontalAlignment = StackAlignment::Center,
                            .verticalAlignment = StackAlignment::Center,
                            .focusable = false});
    if (built) {
        built = SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle, ButtonThemePadding::Zero);
    }

    if (!built) {
        return built;
    }

    icon_ = icon.Value();
    Refresh();
    return SetToolTipFactory(
        ToolTipFactory::CreateLambda([this]() noexcept { return MakeToolTipElement(); }));
}

void ResetToDefaultButton::SetDiffers(bool differs) noexcept {
    if (differs_ != differs) {
        differs_ = differs;
        Refresh();
    }
}

bool ResetToDefaultButton::Differs() const noexcept {
    return differs_;
}

void ResetToDefaultButton::SetKeepSlot(bool keep) noexcept {
    if (keepSlot_ != keep) {
        keepSlot_ = keep;
        Refresh();
    }
}

void ResetToDefaultButton::SetOnReset(Delegate<void()>&& callback) noexcept {
    onReset_ = Move(callback);
}

Text ResetToDefaultButton::DefaultAccessibleText() const noexcept {
    return Text::FromValue(ResetToDefaultToolTip);
}

void ResetToDefaultButton::OnActivated() noexcept {
    Button::OnActivated();
    if (differs_) {
        onReset_.ExecuteIfBound();
    }
}

void ResetToDefaultButton::Refresh() noexcept {
    if (!icon_) {
        return;
    }

    // 다르면 화살표, 아니면 기본 모드는 숨김(자리 유지), 자리 맞춤 모드는 빈 아이콘·비활성이다.
    const StyleBrush brush = differs_
                                 ? StyleBrush::SvgForeground(icons::ResetToDefault, ResetIconExtent)
                                 : StyleBrush::None();
    if (auto set = icon_->SetStyleBrush(brush); !set) {
        Log::Warning(LogResetToDefault, "The reset to default icon could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }

    SetEnabled(differs_);
    SetVisibility(differs_ || keepSlot_ ? Visibility::Visible : Visibility::Hidden);
}

Result<SharedPtr<Element>> ResetToDefaultButton::MakeToolTipElement() noexcept {
    const StringView text = keepSlot_ ? ResetToDefaultRowToolTip : ResetToDefaultToolTip;
    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(text), ToolTipTextSize(*this));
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

} // namespace rocks::ui
