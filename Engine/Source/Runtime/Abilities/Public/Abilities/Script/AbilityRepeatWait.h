#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Abilities/Tasks/RepeatStep.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 Repeat가 주는 기다리기다(Docs/Design/Abilities 9.5절).
//
// 사용 예(Sparks — 0.1초마다 세 발을 쏜다):
//   async fn Burst(shots: AbilityRepeatWait) {   // Launch(Burst(Repeat(0.1, 3)));
//       while (true) {
//           let wait = shots ?? return;
//           for (step in wait.TakeSteps()) { Fire(step.Index); }
//           if (wait.IsFinished()) { return; }
//           await wait.Next;
//       }
//   }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityRepeatWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityRepeatWait(Allocator& allocator) noexcept;
    ~AbilityRepeatWait() noexcept;

    // 마지막 번이다. 0부터 센다. 아직 꺼내지 않은 것이 없으면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Index() const noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsLast() const noexcept;

    // 지난번에 꺼낸 뒤의 것이다.
    ROCKS_FUNCTION(ScriptCallable) Array<RepeatStep> TakeSteps() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<RepeatStep> results_;
};

} // namespace rocks
