#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/UiHostServices.h>

namespace rocks::ui {

Result<SharedPtr<UiTimer>> Application::StartTimer(const SharedPtr<Element>& owner, double interval,
                                                   Delegate<void()>&& callback) noexcept {
    if (!owner || !callback || !math::IsFinite(interval) || interval <= 0) {
        return Result<SharedPtr<UiTimer>>::Failure(ErrorCode::InvalidArgument);
    }

    // 예약은 프레임 시각을 본다 — 암묵 시작 호스트면 프레임을 연다(20.3절).
    EnsureFrame();

    auto timer =
        SharedPtr<UiTimer>::TryMake(allocator_, owner, interval, Move(callback), TimerTime());
    if (!timer) {
        return timer;
    }

    auto added = timers_.TryPushBack(WeakPtr<UiTimer>(timer.Value()));
    return added ? Move(timer) : Result<SharedPtr<UiTimer>>::Failure(added.Error());
}

Result<SharedPtr<UiTimer>> Application::StartFrameTimer(const SharedPtr<Element>& owner,
                                                        Delegate<void(double)>&& frame) noexcept {
    if (!owner || !frame) {
        return Result<SharedPtr<UiTimer>>::Failure(ErrorCode::InvalidArgument);
    }

    EnsureFrame();

    auto timer = SharedPtr<UiTimer>::TryMake(allocator_, owner, Move(frame), TimerTime());
    if (!timer) {
        return timer;
    }

    auto stored = timers_.TryPushBack(WeakPtr<UiTimer>(timer.Value()));
    return stored ? Move(timer) : Result<SharedPtr<UiTimer>>::Failure(stored.Error());
}

Result<void> Application::RescheduleTimer(UiTimer& timer, double interval) noexcept {
    if (timer.frame_.IsBound() || !math::IsFinite(interval) || interval <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool owned = false;
    for (const auto& weak : timers_) {
        if (auto held = weak.Lock(); held.Get() == &timer) {
            owned = true;
            break;
        }
    }

    if (!owned) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    timer.interval_ = interval;
    timer.due_ = TimerTime() + interval;
    return Result<void>::Success();
}

bool Application::HasPendingHostActions() const noexcept {
    return host_ &&
           (host_->PendingFrameActionCount() != 0 || host_->PendingLayoutActionCount() != 0);
}

double Application::SecondsUntilNextTimer() const noexcept {
    // 보낼 합성 이동이 남았으면 바로 깨운다(20.14절 — 바뀐 grid를 그린 뒤 hover가 낡지 않게).
    if (HasPendingPointerSynthesis()) {
        return 0;
    }

    double wait = SecondsUntilNextToolTip();
    if (timers_.IsEmpty() || !root_) {
        return wait;
    }

    // 대기 시간은 지금 시계로 잰다(20.3절).
    const double now = WaitClock();
    for (const auto& weak : timers_) {
        auto timer = weak.Lock();
        if (!timer) {
            continue;
        }

        // 진행해도 실행되지 않을 타이머(owner가 사라졌거나 루트 트리 밖 — 닫힌 탭의 내용을 페이지가
        // 쥐고 있을 때)는 앱을 깨우지 않는다(20.3절). 트리에 다시 붙으면 다음 대기 계산부터 다시
        // 본다.
        auto owner = timer->owner_.Lock();
        if (!owner || !owner->IsWithin(*root_)) {
            continue;
        }

        // 프레임 타이머는 매 프레임 돈다(애니메이션).
        if (timer->frame_.IsBound()) {
            return 0;
        }

        wait = math::Min(wait, math::Max(0.0, timer->due_ - now));
    }

    return wait;
}

void Application::AdvanceTimers() noexcept {
    // 프레임마다 한 번이다(같은 프레임의 배치를 여러 번 해도 타이머는 한 번 진행한다).
    if (runningTimers_ || timers_.IsEmpty() || !root_ || timerFrame_ == frameSerial_) {
        return;
    }

    timerFrame_ = frameSerial_;
    runningTimers_ = true;
    const double now = TimerTime();
    const double delta = frameTime_.delta;
    usize limit = timers_.Size();
    for (usize i = 0; i < limit;) {
        auto timer = timers_[i].Lock();
        if (!timer) {
            (void)timers_.TryRemoveAt(i);
            --limit;
            continue;
        }

        if (root_) {
            timer->Advance(now, delta, *root_);
        }

        ++i;
    }

    runningTimers_ = false;
}

UiTimer::UiTimer(const SharedPtr<Element>& owner, double interval, Delegate<void()>&& callback,
                 double start) noexcept
    : owner_(owner), interval_(interval), due_(start + interval), callback_(Move(callback)) {
}

UiTimer::UiTimer(const SharedPtr<Element>& owner, Delegate<void(double)>&& frame,
                 double start) noexcept
    : owner_(owner), interval_(0), due_(start), frame_(Move(frame)) {
}

double Application::TimerTime() const noexcept {
    // 등록·진행 모두 프레임 시각이다(UE RegisterActiveTimer가 GetCurrentTime — SWidget.cpp 1898행).
    return frameTime_.current;
}

void UiTimer::Advance(double now, double delta, const Element& root) noexcept {
    if (frame_) {
        // 자른 프레임 간격 이하만 진행한다(UE active timer에 앱 DeltaTime — 20.3절). 이번 프레임에
        // 건 타이머는 0이다.
        const double elapsed = math::Min(math::Max(0.0, now - due_), delta);
        due_ = now;
        // 입력이 비활성화된 화면도 페이드아웃을 마칠 수 있다.
        auto owner = owner_.Lock();
        if (owner && owner->IsWithin(root)) {
            frame_.ExecuteIfBound(elapsed);
        }

        return;
    }

    if (now < due_) {
        return;
    }

    due_ = now + interval_;
    auto owner = owner_.Lock();
    if (owner && owner->IsInputPathActive(root, false)) {
        callback_.ExecuteIfBound();
    }
}

} // namespace rocks::ui
