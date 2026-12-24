#include "AbilityInstance.h"
#include "AbilityList.h"
#include "AbilitySystemState.h"
#include "AbilityTaskAccess.h"
#include "AbilityWorldState.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/FindAbilitySystem.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks {

namespace detail {

void AbilityTaskAccess::Bind(AbilityTask& task, const SharedPtr<AbilityInstance>& instance,
                             const SharedPtr<AbilityWorldState>& state) noexcept {
    task.instance_ = WeakPtr<AbilityInstance>(instance);
    task.state_ = state;
    task.run_ = instance->run;
}

Result<void> AbilityTaskAccess::Prepare(AbilityTask& task) noexcept {
    return task.Prepare();
}

SharedPtr<AbilityInstance> AbilityTaskAccess::Instance(const AbilityTask& task) noexcept {
    return task.instance_.Lock();
}

void AbilityTaskAccess::RunTimer(AbilityTask& task) noexcept {
    if (!task.IsFinished()) {
        task.OnTimer();
    }
}

} // namespace detail

namespace {

// now보다 뒤인 가장 이른 때에 가깝다. 게임 시간이 now인 프레임에는 아직 오지 않은 때다.
double JustAfter(double now) noexcept {
    return now + math::Max(now, 1.0) * math::MachineEpsilon<double>;
}

} // namespace

AbilityTask::AbilityTask(Allocator& allocator) noexcept
    : GameplayTask(allocator), timer_(detail::EffectSchedule::NoSlot) {
}

AbilityTask::~AbilityTask() noexcept {
    ReleaseTimer();
}

Result<void> AbilityTask::CheckStart(const Ability& ability) noexcept {
    return detail::AbilityList::CheckTask(ability.instance_);
}

Result<void> AbilityTask::Run(Ability& ability, const SharedPtr<AbilityTask>& task) noexcept {
    return ability.instance_ != nullptr
               ? ability.instance_->list.StartTask(*ability.instance_, task)
               : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AbilityTask::Prepare() noexcept {
    return Result<void>::Success();
}

void AbilityTask::OnTimer() noexcept {
}

void AbilityTask::OnDestroy(bool ownerFinished) noexcept {
    GameplayTask::OnDestroy(ownerFinished);
    ReleaseTimer();
    state_.Reset();
    instance_.Reset();
}

bool AbilityTask::NotifyThrough(void* target, void (*call)(void*) noexcept) noexcept {
    const SharedPtr<detail::AbilityInstance> instance = instance_.Lock();
    if (IsFinished() || !instance) {
        return false;
    }

    // 함수가 이 task를 끝내도 함수와 그 캡처는 돌아올 때까지 남는다.
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    return instance->list.CallFromTask(instance, run_, target, call,
                                       detail::AbilityInstance::Phase::Running);
}

bool AbilityTask::NotifyEndingThrough(void* target, void (*call)(void*) noexcept) noexcept {
    const SharedPtr<detail::AbilityInstance> instance = instance_.Lock();
    return !IsFinished() && instance &&
           instance->list.CallFromTask(instance, run_, target, call,
                                       detail::AbilityInstance::Phase::Ending);
}

bool AbilityTask::IsAbilityCancelled() const noexcept {
    const SharedPtr<detail::AbilityInstance> instance = instance_.Lock();
    return instance && instance->run == run_ &&
           instance->phase == detail::AbilityInstance::Phase::Ending && instance->cancelled;
}

AbilitySystemComponent* AbilityTask::AbilitySystem() const noexcept {
    const SharedPtr<detail::AbilityInstance> instance = instance_.Lock();
    return instance && instance->grant != nullptr ? &instance->list.Owner().Component() : nullptr;
}

Result<ObjectHandle> AbilityTask::ResolveTarget(ObjectHandle target) const noexcept {
    using Found = Result<ObjectHandle>;
    AbilitySystemComponent* const own = AbilitySystem();
    if (own == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    if (target.IsNull()) {
        return Found::Success(own->Handle());
    }

    const ObjectHandle found = FindAbilitySystem(own->GetWorld(), target);
    return found.IsNull() ? Found::Failure(ErrorCode::NotFound) : Found::Success(found);
}

// --- 시각 ---

double AbilityTask::Now() const noexcept {
    const AbilitySystemComponent* const own = AbilitySystem();
    if (own == nullptr || !state_) {
        platform::Fatal("AbilityTask::Now called on a task that no ability runs");
    }

    return state_->itemTime.HasValue() ? state_->itemTime.Value()
                                       : own->GetWorld().Clock().GameTimeSeconds();
}

Result<void> AbilityTask::SetTimer(double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AbilitySystemComponent* const own = AbilitySystem();
    if (own == nullptr || !state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 0초는 이번 프레임의 끝을 넘긴다. 일정이 이번 프레임의 앞선 때를 처리하고 있어도 그렇다.
    return SetTimerAt(seconds == 0.0
                          ? JustAfter(own->GetWorld().Clock().GameTimeSeconds())
                          : Now() + math::Max(seconds, static_cast<double>(AbilityMinimumSeconds)));
}

Result<void> AbilityTask::SetTimerAt(double time) noexcept {
    if (!math::IsFinite(time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AbilitySystemComponent* const own = AbilitySystem();
    if (IsFinished() || own == nullptr || !state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 일정을 처리하는 가운데 지난 때를 정하면 한 프레임이 끝나지 않는다. 이번 프레임을 넘긴 때는
    // 그럴 일이 없다. 프레임이 1ms보다 짧아도 0초는 바로 다음 프레임이다.
    const double now = own->GetWorld().Clock().GameTimeSeconds();
    const double earliest =
        state_->itemTime.HasValue()
            ? math::Min(state_->itemTime.Value() + AbilityMinimumSeconds, JustAfter(now))
            : now;

    if (timer_ == detail::EffectSchedule::NoSlot) {
        const auto slot = state_->schedule.CreateTimer(SharedFromThis());
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        timer_ = slot.Value();
    }

    state_->schedule.Start(timer_, math::Max(time, earliest));
    return Result<void>::Success();
}

void AbilityTask::ClearTimer() noexcept {
    if (timer_ != detail::EffectSchedule::NoSlot) {
        state_->schedule.Stop(timer_);
    }
}

void AbilityTask::ReleaseTimer() noexcept {
    if (timer_ != detail::EffectSchedule::NoSlot) {
        state_->schedule.Destroy(timer_);
        timer_ = detail::EffectSchedule::NoSlot;
    }
}

} // namespace rocks
