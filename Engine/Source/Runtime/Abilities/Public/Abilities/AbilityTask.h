#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Traits.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Ability;
class AbilitySystemComponent;

namespace detail {
struct AbilityInstance;
struct AbilityTaskAccess;
struct AbilityWorldState;
} // namespace detail

// 능력이 도는 동안 기다리는 일 하나다(UE UAbilityTask — Docs/Design/Abilities 7.1절). 엔진이 주는
// 것은 Abilities/Tasks에 있고, 저마다 Start 하나로 시작한다. 능력이 task를 쥐므로 돌려받은 것은
// 버려도 된다. 능력이 끝나면 함께 끝나고, 그때부터 게임의 함수를 부르지 않는다.
//
// 사용 예(능력 안에서):
//   (void)WaitDelayTask::Start(*this, 0.5f, [this]() noexcept { Fire(); });
//
// 게임이 만드는 task는 이 클래스를 상속하고 StartNew로 Start를 만든다. 게임의 함수는 Notify로 감싸
// 부른다.
//
//   class WaitLandedTask final : public AbilityTask {
//   public:
//       using Callback = Function<void()>;
//
//       template <class Call>
//       static Result<SharedPtr<WaitLandedTask>> Start(Ability& ability, Call&& function) noexcept
//       {
//           return StartNew<WaitLandedTask>(ability, Forward<Call>(function));
//       }
//
//       // StartNew만 부른다.
//       WaitLandedTask(Allocator& allocator, Callback&& function) noexcept
//           : AbilityTask(allocator), callback_(Move(function)) {}
//
//   private:
//       void Activate() noexcept override { Look(); }
//       void OnTimer() noexcept override { Look(); }
//
//       void Look() noexcept {
//           if (!IsLanded(AvatarActor())) { (void)SetTimer(0.05); return; }
//           Notify([this]() noexcept { callback_(); });
//           EndTask();
//       }
//
//       Callback callback_;
//   };
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityTask : public GameplayTask {
public:
    explicit AbilityTask(Allocator& allocator) noexcept;
    ~AbilityTask() noexcept override;

protected:
    // Task(Allocator&, Task::Callback&&, args...)를 만들어 ability의 것으로 시작한다. 기다리던
    // 것이 이미 이루어졌으면 이 안에서 함수를 부른다. 그때 돌려받는 task는 끝난 것일 수 있다.
    //
    // 오류: ability가 돌고 있지 않으면 NotReady(OnEnd 안도 그렇다), 크기 계산과 CanActivate
    // 안이면 Busy, 함수 안에서 또 시작하기를 너무 깊이 되풀이했으면 CapacityExceeded, Prepare의
    // 오류, 할당 실패. 오류면 함수를 부르지 않았고 아무것도 남지 않는다.
    template <class Task, class Call, class... Args>
    static Result<SharedPtr<Task>> StartNew(Ability& ability, Call&& function,
                                            Args&&... args) noexcept {
        using Started = Result<SharedPtr<Task>>;
        if (auto usable = CheckStart(ability); !usable) {
            return Started::Failure(usable.Error());
        }

        auto callback =
            Task::Callback::TryCreate(CurrentGameplayTaskAllocator(), Forward<Call>(function));
        if (!callback) {
            return Started::Failure(callback.Error());
        }

        auto made = Create<Task>(Move(callback.Value()), Forward<Args>(args)...);
        if (!made) {
            return made;
        }

        if (auto started = Run(ability, made.Value()); !started) {
            return Started::Failure(started.Error());
        }

        return made;
    }

    // --- 재정의 ---

    // 시작하기 전에 값을 확인하고 필요한 것을 얻는다. 실패를 돌려주면 시작하지 않고 Start가 그
    // 오류를 돌려준다. 아직 GetWorld를 쓸 수 없다. AbilitySystem의 World를 쓴다. 여기서 Actor를
    // 만들어도 된다. 그 Actor가 능력을 끝냈으면 Start는 NotReady다. 성공을 돌려주고도 시작하지
    // 못하면 OnDestroy 없이 소멸자만 부른다.
    virtual Result<void> Prepare() noexcept;

    // SetTimer로 정한 때가 되었다.
    virtual void OnTimer() noexcept;

    // 재정의는 기반을 먼저 부른다.
    void OnDestroy(bool ownerFinished) noexcept override;

    // --- 파생이 부르는 함수 ---

    // call을 능력의 함수와 같은 자리에서 부른다(UE ShouldBroadcastAbilityTaskDelegates). 능력이 이
    // task를 시작한 그 시작으로 아직 돌 때만 부른다. 반환: 불렀는지다. 부른 뒤에는 능력도 이
    // task도 끝났을 수 있으므로 IsFinished를 본다.
    //
    // Activate와 OnTimer 안에서는 돌아올 때까지 이 객체가 남는다. 다른 곳(감시 함수)에서 부르고 그
    // 뒤에도 이 객체를 쓰려면 먼저 쥔다.
    //   const SharedPtr<GameplayTask> hold = SharedFromThis();
    //   (void)Notify([this]() noexcept { callback_(); });
    //   EndTask();
    template <class Call>
    bool Notify(Call&& call) noexcept {
        using Target = RemoveReferenceT<Call>;
        return NotifyThrough(const_cast<void*>(static_cast<const void*>(&call)),
                             [](void* target) noexcept { (*static_cast<Target*>(target))(); });
    }

    // 능력이 끝나며 함께 끝날 때 call을 부른다. OnDestroy(true)의 재정의가 기반을 부르기 전에만
    // 듣는다. 능력의 OnEnd보다 먼저이고, call 안은 OnEnd 안과 같다. 새 task는 시작하지 못한다.
    // 반환: 불렀는지다. 부른 뒤에는 call이 이 task를 끝냈을 수 있으므로 IsFinished를 보고, 끝났으면
    // 기반을 부르지 않는다.
    template <class Call>
    bool NotifyEnding(Call&& call) noexcept {
        using Target = RemoveReferenceT<Call>;
        return NotifyEndingThrough(
            const_cast<void*>(static_cast<const void*>(&call)),
            [](void* target) noexcept { (*static_cast<Target*>(target))(); });
    }

    // 능력이 취소되어 끝나는 중인지다. NotifyEnding을 부를 때 본다.
    bool IsAbilityCancelled() const noexcept;

    // 능력을 가진 컴포넌트다. 끝난 task면 null이다.
    AbilitySystemComponent* AbilitySystem() const noexcept;

    // target의 능력 컴포넌트다. target은 Actor나 AbilitySystemComponent이고, null이면 능력을 가진
    // 컴포넌트다. 오류: 능력 체계가 없는 대상이면 NotFound, 끝난 task면 NotReady.
    Result<ObjectHandle> ResolveTarget(ObjectHandle target) const noexcept;

    // --- 시각(7.1절) ---

    // 지금이다(초, World의 게임 시간). OnTimer 안에서는 정한 때다. 끝난 task에서 부르지 않는다.
    double Now() const noexcept;

    // 지금부터 seconds 뒤에 OnTimer를 부른다. 이미 정한 때가 있으면 바꾼다. 0이면 다음 프레임이고,
    // 0보다 크고 AbilityMinimumSeconds보다 짧으면 그만큼으로 한다. Prepare에서도 부를 수 있다. 한
    // 번 성공하면 그 뒤로는 할당 때문에 실패하지 않는다. 오류: 음수나 유한하지 않은 값이면
    // InvalidArgument, 끝난 task면 NotReady, 할당 실패.
    Result<void> SetTimer(double seconds) noexcept;

    // 게임 시간 time에 부른다. 되풀이하는 일이 오차를 쌓지 않게 할 때 쓴다. 지난 때면 가장 이른
    // 때에 부른다. OnTimer 안이면 Now에서 AbilityMinimumSeconds 뒤다. 오류는 위와 같다.
    Result<void> SetTimerAt(double time) noexcept;

    // 정한 때를 지운다.
    void ClearTimer() noexcept;

private:
    friend struct detail::AbilityTaskAccess;

    static Result<void> CheckStart(const Ability& ability) noexcept;
    static Result<void> Run(Ability& ability, const SharedPtr<AbilityTask>& task) noexcept;
    bool NotifyThrough(void* target, void (*call)(void*) noexcept) noexcept;
    bool NotifyEndingThrough(void* target, void (*call)(void*) noexcept) noexcept;
    void ReleaseTimer() noexcept;

    WeakPtr<detail::AbilityInstance> instance_;
    // 끝나면 놓는다.
    SharedPtr<detail::AbilityWorldState> state_;
    // 이 task를 시작한 능력의 시작이다.
    uint64 run_ = 0;
    // EffectSchedule의 자리다.
    uint32 timer_;
};

} // namespace rocks
