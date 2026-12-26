#pragma once

#include "../AbilityInstance.h"
#include "AbilityWaitRecord.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class Ability;
class GameplayTask;

namespace detail {

// 스크립트의 기다리기를 task로 시작한다(Docs/Design/Abilities 9.5절).
struct AbilityScriptWaits {
    // task의 함수가 쥐는 것이다. 능력이 끝나 record가 사라졌으면 듣지 않는다.
    using Ref = WeakPtr<AbilityWaitRecord>;

    // Wait 객체를 만들고 start(ability, ref)로 task를 시작한다. start는 task의 Start가 준 것을
    // 돌려주고, 그 함수로 HearInto나 HearNothing이 만든 것을 넘긴다. once면 결과 하나로 끝난다.
    // 시작하지 못하면 Warning을 남기고 취소로 끝난 객체다. 객체를 만들지 못하면 null이다.
    //
    // 사용 예:
    //   return AbilityScriptWaits::Begin<AbilityWait>(
    //       *this, "WaitDelay", true, [&](Ability& ability, const auto& ref) noexcept {
    //           return WaitDelayTask::Start(ability, seconds,
    //           AbilityScriptWaits::HearNothing(ref));
    //       });
    template <class Wait, class Start>
    static WeakObjectRef<Wait> Begin(Ability& ability, StringView function, bool once,
                                     const Start& start) noexcept {
        const SharedPtr<AbilityWaitRecord> record = Make(ability, function, once, TypeIdOf<Wait>());
        if (!record) {
            return {};
        }

        const ObjectHandle handle = record->object.Handle();
        const Run run = Join(ability, record);
        if (run.instance) {
            auto started = start(ability, Ref(record));
            Settle(run, record,
                   started ? Result<SharedPtr<GameplayTask>>::Success(Move(started.Value()))
                           : Result<SharedPtr<GameplayTask>>::Failure(started.Error()));
        }

        return WeakObjectRef<Wait>(handle);
    }

    // 결과를 그대로 넣는 함수다.
    template <class Wait>
    static auto HearInto(const Ref& ref) noexcept {
        return [ref](const auto& value) noexcept {
            if (const SharedPtr<AbilityWaitRecord> record = ref.Lock()) {
                auto copy = value;
                record->template Hear<Wait>(Move(copy));
            }
        };
    }

    // convert(world, 결과) → Result<값>이 만든 값을 넣는 함수다.
    template <class Wait, class Convert>
    static auto HearAs(const Ref& ref, Convert convert) noexcept {
        return [ref, convert](const auto& value) noexcept {
            const SharedPtr<AbilityWaitRecord> record = ref.Lock();
            if (!record) {
                return;
            }

            auto made = convert(record->world, value);
            if (made) {
                record->template Hear<Wait>(Move(made.Value()));
            } else {
                record->HearLost(made.Error());
            }
        };
    }

    // 값이 없는 결과를 듣는 함수다.
    static auto HearNothing(const Ref& ref) noexcept {
        return [ref]() noexcept {
            if (const SharedPtr<AbilityWaitRecord> record = ref.Lock()) {
                record->Hear();
            }
        };
    }

    // task가 끝났다. 스크립트의 기다리기가 아니면 아무 일도 없다.
    static void OnTaskEnded(AbilityInstance& instance, const GameplayTask& task) noexcept;

private:
    // 기다리기를 시작한 능력의 시작이다. instance가 null이면 시작하지 못했다.
    struct Run {
        SharedPtr<AbilityInstance> instance{};
        uint64 run = 0;
    };

    static SharedPtr<AbilityWaitRecord> Make(Ability& ability, StringView function, bool once,
                                             TypeId type) noexcept;
    // record를 도는 능력에 맡긴다. 맡기지 못하면 record를 취소로 끝낸다.
    static Run Join(Ability& ability, const SharedPtr<AbilityWaitRecord>& record) noexcept;
    static void Settle(const Run& run, const SharedPtr<AbilityWaitRecord>& record,
                       Result<SharedPtr<GameplayTask>>&& started) noexcept;
    static void Forget(AbilityInstance& instance, const AbilityWaitRecord& record) noexcept;
};

} // namespace detail
} // namespace rocks
