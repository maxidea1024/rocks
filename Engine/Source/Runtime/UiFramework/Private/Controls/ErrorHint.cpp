#include <UiFramework/Text/PlainLabel.h>

#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

ErrorHint::ErrorHint(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), error_(allocator) {
    SetVisibility(Visibility::Hidden);
}

ErrorHint::~ErrorHint() noexcept = default;

Result<void> ErrorHint::Initialize() noexcept {
    if (rollout_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!rollout || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built =
        icon.Value()->SetStyleBrush(StyleBrush::Svg(icons::Error, icons::Icon16, ThemeSlot::Error));
    if (built) {
        icon.Value()->SetDesiredSize(icons::Icon16);
        built = rollout.Value()->TryAddChild(icon.Value());
    }

    if (built) {
        built = TryAddChild(rollout.Value());
    }

    if (built) {
        built = SetToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeErrorToolTip(); }));
    }

    if (!built) {
        return built;
    }

    rollout_ = rollout.Value();
    icon_ = icon.Value();
    return Result<void>::Success();
}

Result<void> ErrorHint::SetError(const Text& message) noexcept {
    if (!rollout_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!message.IsValid()) {
        return ApplyError({});
    }

    String resolved(allocator_);
    auto done = shaper_->Resolve(message, resolved);
    if (!done) {
        return done;
    }

    return ApplyError(resolved.View());
}

Result<void> ErrorHint::SetErrorText(StringView message) noexcept {
    if (!rollout_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ApplyError(message);
}

Result<void> ErrorHint::ApplyError(StringView message) noexcept {
    const bool had = HasError();
    auto copied = error_.TryAssign(message);
    if (!copied) {
        return copied;
    }

    if (message.IsEmpty()) {
        SetVisibility(Visibility::Hidden);
        return Result<void>::Success();
    }

    SetVisibility(Visibility::Visible);
    if (!had) {
        rollout_->SetScale(0);
        rollout_->AnimateTo(1, ErrorRolloutSeconds, RolloutEasing::Linear);
    }

    return Result<void>::Success();
}

bool ErrorHint::HasError() const noexcept {
    return !error_.IsEmpty();
}

StringView ErrorHint::Error() const noexcept {
    return error_.View();
}

RolloutBox* ErrorHint::Rollout() const noexcept {
    return rollout_.Get();
}

Result<SharedPtr<Element>> ErrorHint::MakeErrorToolTip() noexcept {
    if (error_.IsEmpty()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(error_.View()),
                                DefaultToolTipStyle().text.font.size);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto built = tip.Value()->Construct({.text = label.Value()});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

Vec2 ErrorHint::ComputeDesiredSize(float) const noexcept {
    const Vec2 icon = rollout_ ? rollout_->SlotDesiredSize() : Vec2{};
    return {icon.x + ErrorHintPadding.x + ErrorHintPadding.z,
            icon.y + ErrorHintPadding.y + ErrorHintPadding.w};
}

Result<void> ErrorHint::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!rollout_) {
        return Result<void>::Success();
    }

    // 가운데 정렬이다(UE HAlign·VAlign Center).
    const Vec2 size = rollout_->SlotDesiredSize();
    return rollout_->ArrangeInSlot(GetGeometry().MakeChild(
        size, {1, 0, 0, 1, (geometry.size.x - size.x) * 0.5f, (geometry.size.y - size.y) * 0.5f},
        {}, {}));
}

AccessibleRole ErrorHint::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Text ErrorHint::DefaultAccessibleText() const noexcept {
    return Text::FromValue(error_.View());
}

} // namespace rocks::ui
