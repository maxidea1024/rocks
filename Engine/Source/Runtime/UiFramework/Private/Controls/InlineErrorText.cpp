#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogInlineErrorText{"UiFramework.ErrorText"};
constexpr LinearColor ErrorTextForeground{1, 1, 1, 1};

} // namespace

InlineErrorText::InlineErrorText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetVisibility(Visibility::Collapsed);
}

InlineErrorText::~InlineErrorText() noexcept = default;

Result<void> InlineErrorText::Initialize(float fontSize) noexcept {
    if (rollout_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize > 0 ? fontSize : NormalFontSize;
    auto rollout = SharedPtr<RolloutBox>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), fontSize_);
    if (!rollout || !frame || !label) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(ErrorTextForeground);
    auto built = frame.Value()->Construct({.content = label.Value(),
                                           .padding = FindMetric(ErrorTextPaddingMetric),
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center});
    if (built) {
        cornerRadius_ = FindMetric(ErrorTextCornerRadiusMetric);
        built = frame.Value()->SetStyleBrush(
            StyleBrush::RoundedBox(background_, cornerRadius_, background_, 0));
    }

    if (built) {
        built = rollout.Value()->TryAddChild(frame.Value());
    }

    if (built) {
        built = TryAddChild(rollout.Value());
    }

    if (!built) {
        return built;
    }

    rollout_ = rollout.Value();
    frame_ = frame.Value();
    label_ = label.Value();
    return Result<void>::Success();
}

Result<void> InlineErrorText::SetError(const Text& message) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool had = HasError();
    const bool empty = message.IsEmpty();
    auto shaped = BindPlainLabel(*label_, shaper_, BlankIfEmpty(message), fontSize_);
    if (!shaped) {
        return shaped;
    }

    error_ = empty ? Text() : message.Clone();
    if (empty) {
        SetVisibility(Visibility::Collapsed);
        return Result<void>::Success();
    }

    SetVisibility(shown_);
    // 빈 → 있음일 때만 펼친다(UE ExpandAnimation.Play — 글자만 바뀌면 그대로).
    if (!had) {
        rollout_->SetScale(0);
        rollout_->AnimateTo(1, ErrorRolloutSeconds, RolloutEasing::Linear);
    }

    return Result<void>::Success();
}

bool InlineErrorText::HasError() const noexcept {
    return !error_.IsEmpty();
}

const Text& InlineErrorText::Error() const noexcept {
    return error_;
}

void InlineErrorText::SetShownVisibility(Visibility visibility) noexcept {
    shown_ = visibility;
    if (HasError()) {
        SetVisibility(shown_);
    }
}

void InlineErrorText::SetBackgroundColor(LinearColor color) noexcept {
    background_ = color;
    if (auto applied = ApplyBackground(); !applied) {
        Log::Warning(LogInlineErrorText, "The error text background could not be changed: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> InlineErrorText::ApplyBackground() noexcept {
    if (!frame_) {
        return Result<void>::Success();
    }

    return frame_->SetStyleBrush(
        StyleBrush::RoundedBox(background_, cornerRadius_, background_, 0));
}

void InlineErrorText::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const float radius = host.Metric(ErrorTextCornerRadiusMetric);
    const bool radiusChanged = radius != cornerRadius_;
    cornerRadius_ = radius;
    if (!frame_) {
        return;
    }

    // 두 setter는 같은 값이면 무효화하지 않는다(바뀐 값만 다시 잰다·그린다).
    auto applied = frame_->SetPadding(host.Metric(ErrorTextPaddingMetric));
    if (applied && radiusChanged) {
        applied = ApplyBackground();
    }

    if (!applied) {
        Log::Warning(LogInlineErrorText,
                     "The error text theme values could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> InlineErrorText::SetAutoWrap(bool enabled) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return label_->SetLayoutOptions(0, text::TextAlignment::Left, enabled);
}

RolloutBox* InlineErrorText::Rollout() const noexcept {
    return rollout_.Get();
}

Vec2 InlineErrorText::ComputeDesiredSize(float) const noexcept {
    return rollout_ ? rollout_->SlotDesiredSize() : Vec2{};
}

Result<void> InlineErrorText::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!rollout_) {
        return Result<void>::Success();
    }

    return rollout_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

AccessibleRole InlineErrorText::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

Text InlineErrorText::DefaultAccessibleText() const noexcept {
    return error_.Clone();
}

} // namespace rocks::ui
