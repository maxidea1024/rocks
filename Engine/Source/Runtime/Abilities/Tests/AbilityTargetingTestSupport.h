#pragma once

#include "AbilityBodyTestSupport.h"

#include <Abilities/AbilityTargetActor.generated.h>
#include <Abilities/AbilityTargetActor.h>
#include <Abilities/AbilityTargetActors.generated.h>
#include <Abilities/AbilityTargetActors.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetAnswer.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Core/Optional.h>
#include <World/Physics/HitResult.generated.h>

// 조준 시험의 환경이다(Docs/Design/Abilities 7.4절).
namespace rocks::ability_test {

struct AbilityTargetingScene : AbilityBodyScene {
    // 답을 글로 적고, 고른 것은 chosen에 남긴다.
    void Hear(TargetAnswer answer, const AbilityTargetData& targets) noexcept {
        switch (answer) {
        case TargetAnswer::Chosen:
            Note("chosen");
            break;
        case TargetAnswer::Cancelled:
            Note("cancelled");
            break;
        case TargetAnswer::TimedOut:
            Note("late");
            break;
        }

        auto copy = targets.TryClone();
        if (!copy) {
            platform::Fatal("Test targets could not be copied");
        }

        chosen.Emplace(Move(copy.Value()));
    }

    auto Hearing() noexcept {
        return [this](TargetAnswer answer, const AbilityTargetData& targets) noexcept {
            Hear(answer, targets);
        };
    }

    // T를 만들어 조준한다. 만든 Actor는 aim이고, edit(T&)를 OnAwake 전에 부른다.
    template <class T, class Edit>
    ErrorCode Target(WaitTargetsTask::Options options, const Edit& edit) noexcept {
        options.type = ClassRef<AbilityTargetActor>::Of<T>();
        return WaitTargetsTask::Start(
                   Running(), options,
                   [&](ObjectHandle actor) noexcept -> Result<void> {
                       aim = actor;
                       return TheWorld().With<T>(actor, [&](T& value) noexcept { edit(value); });
                   },
                   Hearing())
            .Error();
    }

    template <class T>
    ErrorCode Target(const WaitTargetsTask::Options& options) noexcept {
        return Target<T>(options, [](T&) noexcept {});
    }

    // 고른 것의 수다. 답을 듣지 않았으면 0이다.
    usize ChosenSize() const noexcept {
        return chosen.HasValue() ? chosen.Value().Size() : 0;
    }

    // 처음 고른 것이 정확히 expected의 Actor들인지다.
    bool ChoseActors(std::initializer_list<ObjectHandle> expected) const noexcept {
        const AbilityTargetActors* const found =
            chosen.HasValue() ? chosen.Value().Find<AbilityTargetActors>(0) : nullptr;
        if (found == nullptr || found->actors.Size() != expected.size()) {
            return found == nullptr && expected.size() == 0 && ChosenSize() == 0;
        }

        usize index = 0;
        for (const ObjectHandle actor : expected) {
            if (found->actors[index++].Handle() != actor) {
                return false;
            }
        }

        return true;
    }

    // 처음 고른 맞은 자리다. 없으면 null이다.
    const HitResult* ChosenHit() const noexcept {
        return chosen.HasValue() ? chosen.Value().Find<HitResult>(0) : nullptr;
    }

    bool IsGone(ObjectHandle actor) noexcept {
        return TheWorld().IsDestroyRequested(actor) || !TheWorld().GetActorState(actor);
    }

    ObjectHandle aim{};
    Optional<AbilityTargetData> chosen;
};

} // namespace rocks::ability_test
