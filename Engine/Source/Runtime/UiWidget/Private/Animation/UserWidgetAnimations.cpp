#include "UserWidgetAnimationSet.h"
#include "WidgetAnimationScheduler.h"

#include <Core/Diagnostics/Log.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetAnimationEvents{"UiWidget.Animation"};

} // namespace

UserWidgetAnimationSet::UserWidgetAnimationSet(Allocator& allocator) noexcept
    : players(allocator), bindings(allocator) {
}

void UserWidgetAnimationSet::Remove(const UserWidgetAnimation* player) noexcept {
    for (usize i = 0; i < players.Size(); ++i) {
        if (players[i].Get() == player) {
            (void)players.TryRemoveAt(i);
            return;
        }
    }
}

void UserWidgetAnimationSet::Notify(Guid animation, WidgetAnimationEvent event, Name tag) noexcept {
    // 부르는 중 결합을 지워도 그 결합 객체는 이 목록이 붙잡는다(53.6.1절 5항).
    Array<SharedPtr<UserWidgetAnimationBinding>> matched(bindings.GetAllocator());
    for (const auto& binding : bindings) {
        if (binding->animation != animation || binding->event != event ||
            (!binding->userTag.IsNone() && binding->userTag != tag)) {
            continue;
        }

        if (auto added = matched.TryPushBack(binding); !added) {
            Log::Warning(LogWidgetAnimationEvents,
                         "An animation event binding could not be called ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    for (const auto& binding : matched) {
        binding->callback.ExecuteIfBound();
    }
}

Result<UserWidgetAnimationSet*> UserWidget::AnimationSet(ObjectRegistry& objects) noexcept {
    if (!animationPlayers_) {
        auto& allocator = objects.ObjectAllocator();
        auto set = SharedPtr<UserWidgetAnimationSet>::TryMake(allocator, allocator);
        if (!set) {
            return Result<UserWidgetAnimationSet*>::Failure(set.Error());
        }

        animationPlayers_ = Move(set.Value());
    }

    return Result<UserWidgetAnimationSet*>::Success(animationPlayers_.Get());
}

Result<SharedPtr<UserWidgetAnimation>> UserWidget::StartAnimation(ObjectRegistry& objects,
                                                                  const WidgetAnimation& clip,
                                                                  WidgetAnimationPlayback&& options,
                                                                  bool queued) noexcept {
    const SharedPtr<Element> live = CachedElement();
    Application* app = live ? Application::Find(*live) : nullptr;
    if (!app) {
        return Result<SharedPtr<UserWidgetAnimation>>::Failure(ErrorCode::NotReady);
    }

    auto& allocator = objects.ObjectAllocator();
    if (auto set = AnimationSet(objects); !set) {
        return Result<SharedPtr<UserWidgetAnimation>>::Failure(set.Error());
    }

    auto made = SharedPtr<UserWidgetAnimation>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    auto& player = *made.Value();
    auto bound = player.Bind(objects, *app, *this, clip, Move(options), made.Value());
    if (!bound) {
        return Result<SharedPtr<UserWidgetAnimation>>::Failure(bound.Error());
    }

    // 프레임 진행은 Application의 일괄 평가기가 한다(53.6.1절 1항).
    bound = WidgetAnimationScheduler::Register(*app, made.Value());
    if (!bound) {
        return Result<SharedPtr<UserWidgetAnimation>>::Failure(bound.Error());
    }

    const auto active = animationPlayers_;
    bound = active->players.TryPushBack(made.Value());
    if (!bound) {
        player.Cancel();
        return Result<SharedPtr<UserWidgetAnimation>>::Failure(bound.Error());
    }

    player.set_ = WeakPtr<UserWidgetAnimationSet>(active);
    if (!queued) {
        bound = player.Advance(0);
        if (!bound) {
            // 첫 프레임이 일부를 넣고 실패했으면 되돌린다(시작하지 않았으므로 onEnded는 없다 —
            // Docs/Design/UiToolkit 41.13절 5항).
            if (player.applied_ && player.options_.restoreState) {
                (void)player.Apply(true);
            }

            active->Remove(&player);
            player.Cancel();
            return Result<SharedPtr<UserWidgetAnimation>>::Failure(bound.Error());
        }
    }

    return made;
}

Result<SharedPtr<UserWidgetAnimation>>
UserWidget::PlayAnimation(ObjectRegistry& objects, const WidgetAnimation& clip,
                          WidgetAnimationPlayback options) noexcept {
    return StartAnimation(objects, clip, Move(options), false);
}

Result<SharedPtr<UserWidgetAnimation>>
UserWidget::QueuePlayAnimation(ObjectRegistry& objects, const WidgetAnimation& clip,
                               WidgetAnimationPlayback options) noexcept {
    return StartAnimation(objects, clip, Move(options), true);
}

void UserWidget::StopAllAnimations() noexcept {
    if (!animationPlayers_) {
        return;
    }

    // 결합은 남기고 재생만 비운다(Stop이 Finished 결합을 부른다 — 53.6.1절 3항).
    const auto set = animationPlayers_;
    auto stopping = Move(set->players);
    set->players = Array<SharedPtr<UserWidgetAnimation>>(stopping.GetAllocator());
    while (!stopping.IsEmpty()) {
        const usize last = stopping.Size() - 1;
        auto player = stopping[last];
        (void)stopping.TryRemoveAt(last);
        player->Stop();
    }
}

void UserWidget::CancelAllAnimations() noexcept {
    if (!animationPlayers_) {
        return;
    }

    // 해체 취소는 onEnded·Finished 결합을 부르지 않는다(UE TearDown — 53.6.1절 3항).
    const auto set = animationPlayers_;
    auto cancelling = Move(set->players);
    set->players = Array<SharedPtr<UserWidgetAnimation>>(cancelling.GetAllocator());
    while (!cancelling.IsEmpty()) {
        const usize last = cancelling.Size() - 1;
        auto player = cancelling[last];
        (void)cancelling.TryRemoveAt(last);
        player->Cancel();
    }
}

bool UserWidget::IsAnyAnimationPlaying() const noexcept {
    if (animationPlayers_) {
        for (const auto& player : animationPlayers_->players) {
            if (player->Status() == WidgetAnimationStatus::Playing ||
                player->Status() == WidgetAnimationStatus::Queued) {
                return true;
            }
        }
    }

    return false;
}

Result<uint64> UserWidget::BindToAnimationEvent(ObjectRegistry& objects, Guid animation,
                                                WidgetAnimationEvent event,
                                                Delegate<void()> callback, Name userTag) noexcept {
    if (animation == Guid{} || !callback.IsBound() || event > WidgetAnimationEvent::Finished) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    auto set = AnimationSet(objects);
    if (!set) {
        return Result<uint64>::Failure(set.Error());
    }

    auto& allocator = objects.ObjectAllocator();
    auto binding = SharedPtr<UserWidgetAnimationBinding>::TryMake(allocator);
    if (!binding) {
        return Result<uint64>::Failure(binding.Error());
    }

    UserWidgetAnimationSet& owner = *set.Value();
    binding.Value()->id = owner.nextBinding;
    binding.Value()->animation = animation;
    binding.Value()->event = event;
    binding.Value()->userTag = userTag;
    binding.Value()->callback = Move(callback);
    if (auto added = owner.bindings.TryPushBack(Move(binding.Value())); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    return Result<uint64>::Success(owner.nextBinding++);
}

Result<void> UserWidget::UnbindFromAnimationEvent(uint64 binding) noexcept {
    if (animationPlayers_) {
        auto& bindings = animationPlayers_->bindings;
        for (usize i = 0; i < bindings.Size(); ++i) {
            if (bindings[i]->id == binding) {
                return bindings.TryRemoveAt(i);
            }
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void UserWidget::UnbindAllFromAnimation(Guid animation) noexcept {
    if (!animationPlayers_) {
        return;
    }

    auto& bindings = animationPlayers_->bindings;
    for (usize i = bindings.Size(); i > 0; --i) {
        if (bindings[i - 1]->animation == animation) {
            (void)bindings.TryRemoveAt(i - 1);
        }
    }
}

} // namespace rocks::ui
