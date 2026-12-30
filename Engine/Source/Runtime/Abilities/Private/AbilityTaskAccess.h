#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class AbilityTask;

namespace detail {

struct AbilityInstance;
struct AbilityWorldState;

// AbilityList와 AbilityWorldSubsystem이 AbilityTask를 부르는 길이다.
struct AbilityTaskAccess {
    // task를 instance의 지금 시작에 잇는다.
    static void Bind(AbilityTask& task, const SharedPtr<AbilityInstance>& instance,
                     const SharedPtr<AbilityWorldState>& state) noexcept;
    // task를 시작한 능력이다. 끝난 task면 null이다.
    static SharedPtr<AbilityInstance> Instance(const AbilityTask& task) noexcept;
    static Result<void> Prepare(AbilityTask& task) noexcept;
    // 끝난 task면 아무 일도 하지 않는다. 부르는 쪽이 task를 쥔다.
    static void RunTimer(AbilityTask& task) noexcept;
};

} // namespace detail
} // namespace rocks
