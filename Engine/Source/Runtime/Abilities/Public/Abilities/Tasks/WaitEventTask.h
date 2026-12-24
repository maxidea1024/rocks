#pragma once

#include <Abilities/AbilityEventData.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

// 태그 이벤트(SendAbilityEvent)를 기다린다(UE UAbilityTask_WaitGameplayEvent —
// Docs/Design/Abilities 7.2절). 능력을 시작시킨 그 이벤트는 듣지 않는다.
//
// 사용 예(칼이 닿는 순간을 애니메이션이 알린다):
//   (void)WaitEventTask::Start(*this, {.tag = swingHit.Id(), .once = false},
//                              [this](const AbilityEventData& event) noexcept {
//                                  (void)ApplyEffectTo(event.target, damageName);
//                              });
class ROCKS_ABILITIES_API WaitEventTask final : public AbilityTask {
public:
    // 이벤트는 부르는 동안만 유효하다. 뒤에 쓰려면 TryClone으로 베낀다.
    using Callback = Function<void(const AbilityEventData&)>;

    struct Options {
        tags::TagId tag{};
        // 거짓이면 tag의 하위 태그도 듣는다.
        bool exact = false;
        // 이벤트를 받는 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: 사전에 없는 태그면 InvalidArgument, 능력 체계가 없는 target이면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitEventTask>> Start(Ability& ability, const Options& options,
                                                  Call&& function) noexcept {
        return StartNew<WaitEventTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitEventTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitEventTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    void OnEvent(const AbilityEventData& event) noexcept;

    Callback callback_;
    Options options_;
    AbilityWatchHandle watch_;
};

} // namespace rocks
