#include "WidgetAnimationScheduler.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetAnimationScheduler{"UiWidget.Animation"};

// Application 부착 자료 key다(주소만 쓴다 — const가 아니라 링커가 다른 상수와 접지 않는다).
char WidgetAnimationSchedulerKey = 0;

} // namespace

WidgetAnimationScheduler::WidgetAnimationScheduler(Allocator& allocator, Application& app) noexcept
    : app_(&app), players_(allocator) {
}

Result<void>
WidgetAnimationScheduler::Register(Application& app,
                                   const SharedPtr<UserWidgetAnimation>& player) noexcept {
    auto* found =
        static_cast<WidgetAnimationScheduler*>(app.FindAttachment(&WidgetAnimationSchedulerKey));
    if (!found) {
        auto& allocator = player->targets_.GetAllocator();
        auto made = SharedPtr<WidgetAnimationScheduler>::TryMake(allocator, allocator, app);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->self_ = WeakPtr<WidgetAnimationScheduler>(made.Value());
        found = made.Value().Get();
        if (auto added = app.AddAttachment(&WidgetAnimationSchedulerKey, Move(made.Value()));
            !added) {
            return added;
        }
    }

    return found->Add(player);
}

const WidgetAnimationScheduler* WidgetAnimationScheduler::Find(const Application& app) noexcept {
    return static_cast<const WidgetAnimationScheduler*>(
        app.FindAttachment(&WidgetAnimationSchedulerKey));
}

Result<void> WidgetAnimationScheduler::StartTimer() noexcept {
    const SharedPtr<Element>& root = app_->GetRoot();
    auto self = self_.Lock();
    if (!root || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app_->StartFrameTimer(
        root, Delegate<void(double)>::CreateWeak(self, &WidgetAnimationScheduler::OnFrame));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    timer_ = Move(timer.Value());
    return Result<void>::Success();
}

void WidgetAnimationScheduler::OnRootChanged() noexcept {
    timer_.Reset();
    if (players_.IsEmpty() || !app_->GetRoot()) {
        return;
    }

    if (auto started = StartTimer(); !started) {
        Log::Warning(LogWidgetAnimationScheduler,
                     "The widget animation scheduler could not restart its frame timer after the "
                     "application root changed ({Error})",
                     ErrorCodeName(started.Error()));
    }
}

Result<void> WidgetAnimationScheduler::Add(const SharedPtr<UserWidgetAnimation>& player) noexcept {
    if (!timer_) {
        if (auto started = StartTimer(); !started) {
            return started;
        }
    }

    if (auto added = players_.TryPushBack(WeakPtr<UserWidgetAnimation>(player)); !added) {
        return added;
    }

    player->scheduler_ = self_;
    return Result<void>::Success();
}

WidgetAnimationStats WidgetAnimationScheduler::Stats() const noexcept {
    WidgetAnimationStats stats;
    stats.frameTimers = timer_ ? 1u : 0u;
    stats.batches = batches_;
    stats.evaluations = evaluations_;
    return stats;
}

void WidgetAnimationScheduler::OnShutdown() noexcept {
    timer_.Reset();
    // 남은 재생은 콜백 없이 끊는다(53.6.1절 2항).
    auto closing = Move(players_);
    for (const auto& weak : closing) {
        auto player = weak.Lock();
        if (!player) {
            continue;
        }

        // 탭을 떼고 바로 닫힌 창이다. 재생은 새 창에서 잇는다.
        Application* moved = MovedTo(*player);
        if (moved && player->Status() != WidgetAnimationStatus::Ended && Register(*moved, player)) {
            continue;
        }

        player->Cancel();
    }
}

Application* WidgetAnimationScheduler::MovedTo(const UserWidgetAnimation& player) const noexcept {
    const auto root = player.root_.Lock();
    Application* found = root ? Application::Find(*root) : nullptr;
    return found != app_ ? found : nullptr;
}

void WidgetAnimationScheduler::OnFrame(double elapsed) noexcept {
    // 이번 프레임의 재생이다(시작 순서). 끝난 재생은 목록에서 뺀다.
    struct Work {
        SharedPtr<UserWidgetAnimation> player;
        UserWidgetAnimation::Step step = UserWidgetAnimation::Step::Idle;
        ErrorCode error = ErrorCode::None;
        // 키 함수가 재생 제어를 바꾸지 않았는지다(바꿨으면 이번 프레임 Finished를 내지 않는다).
        bool kept = true;
    };

    Array<Work> work(players_.GetAllocator());
    const SharedPtr<Element>& root = app_->GetRoot();
    for (usize i = 0; i < players_.Size();) {
        auto player = players_[i].Lock();
        if (!player || player->Status() == WidgetAnimationStatus::Ended) {
            (void)players_.TryRemoveAt(i);
            continue;
        }

        Result<void> handed = Result<void>::Success();
        if (Application* moved = MovedTo(*player)) {
            handed = Register(*moved, player);
            if (handed) {
                (void)players_.TryRemoveAt(i);
                continue;
            }
        }

        ++i;
        // 일시 정지·숨김 중에도 시계 기준을 옮긴다(다시 갈 때 멈춘 동안의 시간을 더하지 않는다).
        auto delta = handed ? player->ClockDelta(elapsed) : Result<double>::Failure(handed.Error());
        Work item{player, UserWidgetAnimation::Step::Idle, ErrorCode::None, true};
        if (!delta) {
            item.error = delta.Error();
        } else if (player->Status() == WidgetAnimationStatus::Paused || !root ||
                   !player->CanAdvance(*root)) {
            continue;
        } else {
            auto step = player->Progress(delta.Value());
            if (!step) {
                item.error = step.Error();
            } else if (step.Value() == UserWidgetAnimation::Step::Idle) {
                continue;
            } else {
                item.step = step.Value();
            }
        }

        if (auto added = work.TryPushBack(Move(item)); !added) {
            Log::Error(LogWidgetAnimationScheduler,
                       "Widget animations could not be evaluated this frame ({Error})",
                       ErrorCodeName(added.Error()));
            return;
        }
    }

    // 평가·적용: 이번 프레임의 모든 재생 값을 먼저 넣는다.
    uint64 evaluated = 0;
    for (Work& item : work) {
        if (item.error != ErrorCode::None ||
            item.player->Status() == WidgetAnimationStatus::Ended) {
            continue;
        }

        ++evaluated;
        if (auto applied = item.player->Apply(false); !applied) {
            item.error = applied.Error();
        }
    }

    if (evaluated > 0) {
        ++batches_;
        evaluations_ += evaluated;
    }

    // 시작 알림: 첫 평가를 마친 재생이다.
    for (const Work& item : work) {
        if (item.error == ErrorCode::None && item.step == UserWidgetAnimation::Step::First &&
            item.player->Status() == WidgetAnimationStatus::Queued) {
            item.player->Begin();
        }
    }

    // 이벤트 키: 시작 알림 뒤, 끝 알림 앞에 재생 순서대로 낸다(53.6.3절 5항 — UE 평가 뒤 사건).
    for (Work& item : work) {
        if (item.error == ErrorCode::None) {
            item.kept = item.player->FireEvents();
        }
    }

    // 끝: 이번 프레임의 평가가 모두 끝난 뒤 재생 순서대로 알린다(UE flush 뒤 Finished).
    for (const Work& item : work) {
        if (item.player->Status() == WidgetAnimationStatus::Ended) {
            continue;
        }

        if (item.error != ErrorCode::None) {
            Log::Error(LogWidgetAnimationScheduler, "A widget animation failed ({Error})",
                       ErrorCodeName(item.error));
            item.player->End(WidgetAnimationEnd::Failed);
        } else if (item.step == UserWidgetAnimation::Step::Finished && item.kept) {
            item.player->End(WidgetAnimationEnd::Finished);
        }
    }

    for (usize i = players_.Size(); i > 0; --i) {
        auto player = players_[i - 1].Lock();
        if (!player || player->Status() == WidgetAnimationStatus::Ended) {
            (void)players_.TryRemoveAt(i - 1);
        }
    }

    if (players_.IsEmpty()) {
        timer_.Reset();
    }
}

WidgetAnimationStats AnimationStats(const Application& app) noexcept {
    const WidgetAnimationScheduler* scheduler = WidgetAnimationScheduler::Find(app);
    return scheduler ? scheduler->Stats() : WidgetAnimationStats{};
}

} // namespace rocks::ui
