#include <UiFramework/Application/ElementAnimation.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

namespace {

// 시작한 프레임과, 시작을 부른 일의 시간이 실려 오는 다음 프레임이다.
constexpr uint32 UncountedFrames = 2;

} // namespace

ElementAnimation::ElementAnimation(Delegate<void(float)>&& step) noexcept : step_(Move(step)) {
}

Result<void> ElementAnimation::Play(Element& owner, double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Application* app = Application::Find(owner);
    const SharedPtr<Element> self =
        owner.Parent() != nullptr ? owner.Parent()->FindChild(&owner) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                                [this](double delta) noexcept { Advance(delta); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    timer_ = Move(timer.Value());
    seconds_ = seconds;
    elapsed_ = 0.0;
    uncounted_ = UncountedFrames;
    return Result<void>::Success();
}

void ElementAnimation::Stop() noexcept {
    timer_.Reset();
}

void ElementAnimation::Advance(double delta) noexcept {
    if (uncounted_ > 0) {
        --uncounted_;
    } else {
        elapsed_ += math::Max(delta, 0.0);
    }

    if (elapsed_ < seconds_) {
        step_.Execute(static_cast<float>(elapsed_ / seconds_));
        return;
    }

    // 도는 타이머는 Application이 쥐고 있어 콜백 안에서 놓아도 된다.
    timer_.Reset();
    step_.Execute(1.0f);
}

} // namespace rocks::ui
