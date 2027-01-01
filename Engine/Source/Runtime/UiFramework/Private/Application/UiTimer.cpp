#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/UiHostServices.h>

namespace rocks::ui {

namespace {

// 모든 Application의 타이머를 건 순서로 잇는다. owner가 다른 창으로 옮겨도 목록은 그대로이고
// app_만 바뀐다.
UiTimer* firstTimer = nullptr;
UiTimer* lastTimer = nullptr;
uint64 nextTimerSerial = 0;

} // namespace

Result<SharedPtr<UiTimer>> Application::StartTimer(const SharedPtr<Element>& owner, double interval,
                                                   Delegate<void()>&& callback) noexcept {
    if (!owner || !callback || !math::IsFinite(interval) || interval <= 0) {
        return Result<SharedPtr<UiTimer>>::Failure(ErrorCode::InvalidArgument);
    }

    // 예약은 프레임 시각을 본다 — 암묵 시작 호스트면 프레임을 연다(20.3절).
    EnsureFrame();

    auto timer = SharedPtr<UiTimer>::TryMake(allocator_, owner, interval, Move(callback), *this);
    if (timer) {
        timer.Value()->self_ = WeakPtr<UiTimer>(timer.Value());
        owner->WatchHostAttachment();
    }

    return timer;
}

Result<SharedPtr<UiTimer>> Application::StartFrameTimer(const SharedPtr<Element>& owner,
                                                        Delegate<void(double)>&& frame) noexcept {
    if (!owner || !frame) {
        return Result<SharedPtr<UiTimer>>::Failure(ErrorCode::InvalidArgument);
    }

    EnsureFrame();

    auto timer = SharedPtr<UiTimer>::TryMake(allocator_, owner, Move(frame), *this);
    if (timer) {
        timer.Value()->self_ = WeakPtr<UiTimer>(timer.Value());
        owner->WatchHostAttachment();
    }

    return timer;
}

Result<void> Application::RescheduleTimer(UiTimer& timer, double interval) noexcept {
    if (timer.frame_.IsBound() || !math::IsFinite(interval) || interval <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (timer.app_ != this) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    timer.interval_ = interval;
    timer.due_ = timer.remaining_ ? interval : TimerTime() + interval;
    return Result<void>::Success();
}

bool Application::HasPendingHostActions() const noexcept {
    return host_ &&
           (host_->PendingFrameActionCount() != 0 || host_->PendingLayoutActionCount() != 0);
}

bool Application::HasPendingLayout() const noexcept {
    return root_ && root_->IsLayoutPending();
}

double Application::SecondsUntilNextTimer() const noexcept {
    // 보낼 합성 이동이 남았으면 바로 깨운다(20.14절 — 바뀐 grid를 그린 뒤 hover가 낡지 않게).
    if (HasPendingPointerSynthesis()) {
        return 0;
    }

    double wait = SecondsUntilNextToolTip();
    if (!root_) {
        return wait;
    }

    // 대기 시간은 지금 시계로 잰다(20.3절).
    const double now = WaitClock();
    for (const UiTimer* timer = firstTimer; timer != nullptr; timer = timer->next_) {
        if (timer->app_ != this) {
            continue;
        }

        // 진행해도 실행되지 않을 타이머(owner가 사라졌거나 루트 트리 밖 — 닫힌 탭의 내용을 페이지가
        // 쥐고 있을 때)는 앱을 깨우지 않는다(20.3절). 트리에 다시 붙으면 다음 대기 계산부터 다시
        // 본다.
        auto owner = timer->owner_.Lock();
        if (!owner || !owner->IsWithin(*root_)) {
            continue;
        }

        // 프레임 타이머는 매 프레임 돈다(애니메이션). 옮겨 온 타이머는 다음 프레임에 마감을 정한다.
        if (timer->frame_.IsBound() || timer->remaining_) {
            return 0;
        }

        wait = math::Min(wait, math::Max(0.0, timer->due_ - now));
    }

    return wait;
}

void Application::AdvanceTimers() noexcept {
    // 프레임마다 한 번이다(같은 프레임의 배치를 여러 번 해도 타이머는 한 번 진행한다).
    if (runningTimers_ || !root_ || timerFrame_ == frameSerial_) {
        return;
    }

    timerFrame_ = frameSerial_;
    runningTimers_ = true;
    const double now = TimerTime();
    const double delta = frameTime_.delta;
    const uint64 end = nextTimerSerial;
    const auto from = [this, end](UiTimer* timer) noexcept {
        while (timer != nullptr && timer->serial_ < end && timer->app_ != this) {
            timer = timer->next_;
        }

        return timer != nullptr && timer->serial_ < end ? timer->self_.Lock()
                                                        : SharedPtr<UiTimer>{};
    };
    SharedPtr<UiTimer> timer = from(firstTimer);
    while (timer) {
        if (root_) {
            timer->Advance(now, delta, *root_);
        }

        // 다음 것을 먼저 붙잡는다. 이 타이머를 놓을 때 콜백이 쥔 다른 타이머도 사라질 수 있다.
        SharedPtr<UiTimer> next = from(timer->next_);
        timer = Move(next);
    }

    runningTimers_ = false;
}

void Application::AdoptTimers(const Element& owner) noexcept {
    for (UiTimer* timer = firstTimer; timer != nullptr; timer = timer->next_) {
        if (timer->app_ != this && timer->owner_.Lock().Get() == &owner) {
            timer->MoveTo(*this);
        }
    }
}

void Application::ReleaseTimers() noexcept {
    for (UiTimer* timer = firstTimer; timer != nullptr; timer = timer->next_) {
        if (timer->app_ == this) {
            timer->Release();
        }
    }
}

UiTimer::UiTimer(const SharedPtr<Element>& owner, double interval, Delegate<void()>&& callback,
                 Application& app) noexcept
    : owner_(owner), interval_(interval), due_(app.TimerTime() + interval),
      callback_(Move(callback)), app_(&app) {
    Link();
}

UiTimer::UiTimer(const SharedPtr<Element>& owner, Delegate<void(double)>&& frame,
                 Application& app) noexcept
    : owner_(owner), interval_(0), due_(app.TimerTime()), frame_(Move(frame)), app_(&app) {
    Link();
}

UiTimer::~UiTimer() noexcept {
    (previous_ != nullptr ? previous_->next_ : firstTimer) = next_;
    (next_ != nullptr ? next_->previous_ : lastTimer) = previous_;
}

void UiTimer::Link() noexcept {
    serial_ = nextTimerSerial++;
    previous_ = lastTimer;
    (lastTimer != nullptr ? lastTimer->next_ : firstTimer) = this;
    lastTimer = this;
}

void UiTimer::Release() noexcept {
    if (!remaining_) {
        due_ = math::Clamp(due_ - app_->TimerTime(), 0.0, interval_);
        remaining_ = true;
    }

    app_ = nullptr;
}

void UiTimer::MoveTo(Application& app) noexcept {
    Release();
    app_ = &app;
}

double Application::TimerTime() const noexcept {
    // 등록·진행 모두 프레임 시각이다(UE RegisterActiveTimer가 GetCurrentTime — SWidget.cpp 1898행).
    return frameTime_.current;
}

void UiTimer::Advance(double now, double delta, const Element& root) noexcept {
    if (running_) {
        return;
    }

    if (remaining_) {
        due_ += now;
        remaining_ = false;
    }

    if (frame_) {
        // 자른 프레임 간격 이하만 진행한다(UE active timer에 앱 DeltaTime — 20.3절). 이번 프레임에
        // 건 타이머는 0이다.
        const double elapsed = math::Min(math::Max(0.0, now - due_), delta);
        due_ = now;
        // 입력이 비활성화된 화면도 페이드아웃을 마칠 수 있다.
        auto owner = owner_.Lock();
        if (owner && owner->IsWithin(root)) {
            running_ = true;
            frame_.ExecuteIfBound(elapsed);
            running_ = false;
        }

        return;
    }

    if (now < due_) {
        return;
    }

    due_ = now + interval_;
    auto owner = owner_.Lock();
    if (owner && owner->IsInputPathActive(root, false)) {
        running_ = true;
        callback_.ExecuteIfBound();
        running_ = false;
    }
}

} // namespace rocks::ui
