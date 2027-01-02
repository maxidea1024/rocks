#include <Core/Diagnostics/Log.h>
#include <Core/Math/Easing.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/RolloutBox.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRolloutBox{"UiFramework.Layout"};
// UE Cubic easing의 지수다(EaseInAlpha·EaseOutAlpha(alpha, 3)).
constexpr float CubicExponent = 3.0f;

float ClampUnit(float value) noexcept {
    return value < 0 ? 0.0f : (value > 1 ? 1.0f : value);
}

float Ease(RolloutEasing easing, float alpha) noexcept {
    switch (easing) {
    case RolloutEasing::CubicIn:
        return math::EaseInAlpha(alpha, CubicExponent);
    case RolloutEasing::CubicOut:
        return math::EaseOutAlpha(alpha, CubicExponent);
    case RolloutEasing::Linear:
        break;
    }

    return alpha;
}

} // namespace

RolloutBox::RolloutBox(Allocator& allocator) noexcept : Element(allocator) {
    // 펼치는 동안 자식의 넘친 부분을 자른다.
    SetClipToBounds(true);
}

RolloutBox::~RolloutBox() noexcept = default;

Result<void> RolloutBox::TryAddChild(const SharedPtr<Element>& child) noexcept {
    if (ChildCount() != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return Element::TryAddChild(child);
}

float RolloutBox::Scale() const noexcept {
    return scale_;
}

void RolloutBox::SetScale(float scale) noexcept {
    if (!math::IsFinite(scale)) {
        Log::Warning(LogRolloutBox, "A non-finite rollout scale was ignored");
        return;
    }

    timer_.Reset();
    target_ = ClampUnit(scale);
    Apply(target_);
}

void RolloutBox::AnimateTo(float target, double seconds, RolloutEasing easing) noexcept {
    if (!math::IsFinite(target)) {
        Log::Warning(LogRolloutBox, "A non-finite rollout target was ignored");
        return;
    }

    target_ = ClampUnit(target);
    if (!math::IsFinite(seconds) || seconds <= 0 || target_ == scale_) {
        timer_.Reset();
        Apply(target_);
        onFinished_.ExecuteIfBound();
        return;
    }

    from_ = scale_;
    duration_ = seconds;
    elapsed_ = 0;
    easing_ = easing;
    if (timer_) {
        return;
    }

    // 트리 밖(루트·떼어 냄)이거나 Application이 없으면 타이머 주인이 될 수 없다 — 끝값으로 간다
    // (정상 경로: 보이지 않는 요소의 애니메이션은 의미가 없다).
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        Apply(target_);
        onFinished_.ExecuteIfBound();
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double delta) noexcept { Step(delta); }));
    if (!timer) {
        Log::Warning(LogRolloutBox, "The rollout animation timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        Apply(target_);
        onFinished_.ExecuteIfBound();
        return;
    }

    timer_ = timer.Value();
}

bool RolloutBox::IsAnimating() const noexcept {
    return static_cast<bool>(timer_);
}

void RolloutBox::SetOnFinished(Delegate<void()>&& callback) noexcept {
    onFinished_ = Move(callback);
}

void RolloutBox::Step(double delta) noexcept {
    elapsed_ += delta > 0 ? delta : 0;
    const double alpha = elapsed_ >= duration_ ? 1.0 : elapsed_ / duration_;
    const float eased = Ease(easing_, static_cast<float>(alpha));
    Apply(from_ + (target_ - from_) * eased);
    if (alpha >= 1.0) {
        Apply(target_);
        // 콜백 안에서 자기 타이머를 놓는다 — Application은 약한 참조로 들고 있다.
        timer_.Reset();
        onFinished_.ExecuteIfBound();
    }
}

void RolloutBox::Apply(float scale) noexcept {
    if (scale == scale_) {
        return;
    }

    scale_ = scale;
    InvalidateLayout();
}

void RolloutBox::SetFillAllotted(bool fill) noexcept {
    if (fillAllotted_ != fill) {
        fillAllotted_ = fill;
        InvalidateLayout();
    }
}

Vec2 RolloutBox::ComputeDesiredSize(float) const noexcept {
    const Element* child = ChildAt(0);
    if (!child || child->GetVisibility() == Visibility::Collapsed) {
        return {};
    }

    const Vec2 size = child->SlotDesiredSize();
    return {size.x, size.y * scale_};
}

Vec2 RolloutBox::MeasureForWidth(float width) noexcept {
    Element* child = ChildAt(0);
    const Vec2 size = child ? child->MeasureInSlot(width) : Vec2{};
    return {size.x, size.y * scale_};
}

Result<void> RolloutBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* child = ChildAt(0);
    if (!child || child->GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    // 자식은 이 폭에서 잰 높이(배율 전)로 두고 넘치는 부분은 clip이 자른다.
    const float height = fillAllotted_
                             ? geometry.size.y
                             : math::Max(geometry.size.y, child->MeasureInSlot(geometry.size.x).y);
    return child->ArrangeInSlot(
        GetGeometry().MakeChild({geometry.size.x, height}, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::ui
