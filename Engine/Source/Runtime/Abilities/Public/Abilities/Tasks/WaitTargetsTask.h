#pragma once

#include <Abilities/AbilityTargetActor.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/TargetAnswer.h>
#include <Abilities/TargetConfirm.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/Traits.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 조준해서 대상을 고르기를 기다린다(UE UAbilityTask_WaitTargetData, …VisualizeTargeting —
// Docs/Design/Abilities 7.4절). 몸이 바뀌거나 조준 Actor가 사라지면 Cancelled다.
//
// 사용 예(바라보는 적을 확인받아 고른다):
//   (void)WaitTargetsTask::Start(
//       *this, {.type = ClassRef<AbilityTargetActor>::Of<TargetTraceActor>()},
//       [&](ObjectHandle actor) noexcept {
//           return world.With<TargetTraceActor>(actor, [](TargetTraceActor& aim) noexcept {
//               aim.maxRange = 3000.0;
//           });
//       },
//       [this](TargetAnswer answer, const AbilityTargetData& targets) noexcept {
//           if (answer == TargetAnswer::Chosen) { (void)ApplyEffectToTargets(targets, damageName);
//           } (void)End();
//       });
class ROCKS_ABILITIES_API WaitTargetsTask final : public AbilityTask {
public:
    // targets는 Chosen일 때만 들어 있고, 부르는 동안만 유효하다. 마지막 답이면 부르기 전에 조준을
    // 끝낸다. 그래서 이 안에서 같은 조준 Actor로 새로 시작해도 된다.
    using Callback = Function<void(TargetAnswer answer, const AbilityTargetData& targets)>;

    struct Options {
        // 만들어 쓸 조준 Actor다. task가 끝나면 없앤다. 몸 Actor의 자리에 두고, 소유자는 능력을
        // 가진 Actor, 원인은 몸 Actor다.
        ClassRef<AbilityTargetActor> type{};
        // 이미 있는 조준 Actor다. 끝나도 없애지 않는다. type과 이것 가운데 하나만 정한다.
        ObjectHandle actor{};
        TargetConfirm confirm = TargetConfirm::Ask;
        // 조준할 수 있는 게임 시간(초)이다. 0이면 정하지 않는다.
        double seconds = 0.0;
        // 거짓이면 고를 때마다 답하고 계속 조준한다. Instant와는 쓰지 못한다.
        bool once = true;
    };

    // prepare(ObjectHandle) → Result<void>는 type으로 만든 Actor의 OnAwake 전에 부른다. 거리나
    // 거르기를 채우는 자리다. actor를 주었으면 부르지 않는다.
    //
    // 오류: type과 actor를 둘 다 정했거나 정하지 않았거나, 음수나 유한하지 않은 seconds거나, once를
    // 끈 Instant거나, 조준 Actor의 클래스가 아닌 type이나 filter.requiredClass면 InvalidArgument,
    // 등록되지 않은 클래스거나 몸이 없거나 떠나는 가운데면 NotFound. actor가 조준 Actor가 아니면
    // TypeMismatch, 이미 조준하고 있으면 Busy, 아직 다 만들지 않았으면 NotReady, 없애기로 했으면
    // Destroyed, 사라졌거나 Actor가 아니면 StaleHandle. 조준 Actor의 CheckSettings와 prepare의
    // 오류, World::SpawnActor의 오류, 나머지는 AbilityTask::StartNew와 같다.
    template <class Prepare, class Call>
    static Result<SharedPtr<WaitTargetsTask>> Start(Ability& ability, const Options& options,
                                                    Prepare&& prepare, Call&& function) noexcept {
        using Target = RemoveReferenceT<Prepare>;
        const Preparation preparation{
            const_cast<void*>(static_cast<const void*>(&prepare)),
            [](void* target, ObjectHandle actor) noexcept -> Result<void> {
                return (*static_cast<Target*>(target))(actor);
            }};
        return StartNew<WaitTargetsTask>(ability, Forward<Call>(function), options, preparation);
    }

    template <class Call>
    static Result<SharedPtr<WaitTargetsTask>> Start(Ability& ability, const Options& options,
                                                    Call&& function) noexcept {
        return StartNew<WaitTargetsTask>(ability, Forward<Call>(function), options, Preparation{});
    }

    // Start가 넘기는 prepare다. Start가 돌아올 때까지만 쓴다.
    struct Preparation {
        void* target = nullptr;
        Result<void> (*call)(void* target, ObjectHandle actor) noexcept = nullptr;
    };

    // Start만 부른다.
    WaitTargetsTask(Allocator& allocator, Callback&& function, const Options& options,
                    const Preparation& preparation) noexcept;
    ~WaitTargetsTask() noexcept override;

    // 조준 Actor다. 사라졌으면 null이다.
    ObjectHandle TargetActor() const noexcept {
        return actor_;
    }

    StringView DebugName() const noexcept override {
        return "WaitTargetsTask";
    }

private:
    friend class AbilityTargetActor;

    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnTimer() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;

    Result<void> TakeActor(World& world) noexcept;
    Result<void> SpawnActor(World& world, const Preparation& preparation) noexcept;
    Result<void> WatchAnswers() noexcept;

    // --- AbilityTargetActor가 부르는 함수 ---

    // 몸이 그대로인지다. 바뀌었으면 취소한다. 반환: 계속 조준하는지다.
    bool KeepAiming() noexcept;
    void Submit() noexcept;
    void Cancel() noexcept;
    // 조준 Actor가 사라졌다. 다음 프레임에 취소한다. Actor를 정리하는 가운데 게임의 함수를 부르지
    // 않기 위해서다.
    void LoseActor() noexcept;
    ObjectHandle System() const noexcept {
        return system_;
    }

    void Finish(TargetAnswer answer, const AbilityTargetData* targets = nullptr) noexcept;
    void StopTargeting(World& world) noexcept;
    void DropActor(World& world) noexcept;

    Callback callback_;
    Options options_;
    // Prepare가 쓴 뒤 비운다.
    Preparation preparation_;
    AbilityWatchHandle watch_;
    ObjectHandle avatar_{};
    // 능력을 가진 AbilitySystemComponent다. 능력이 끝나는 가운데도 조준 Actor가 본다.
    ObjectHandle system_{};
    ObjectHandle actor_{};
    // actor_를 이 task가 만들었으면 그 World다. 아니면 null이다.
    World* spawnWorld_ = nullptr;
    // actor_의 StartTargeting을 불렀고 StopTargeting은 아직이다.
    bool targeting_ = false;
    // 고르는 중이거나 고른 것을 넘기는 중이다.
    bool choosing_ = false;
    // 마지막 답을 냈다.
    bool answered_ = false;
};

} // namespace rocks
