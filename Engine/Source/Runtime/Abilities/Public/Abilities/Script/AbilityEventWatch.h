#pragma once

#include <Abilities/Script/AbilityScriptEvent.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

// 능력 체계가 받는 이벤트를 듣는 Sparks 객체다(UE UAbilityAsync_WaitGameplayEvent —
// Docs/Design/Abilities 9.4절). AbilitySystemComponent의 WatchEvent가 준다. 컴포넌트가 World를 떠날
// 때까지 살고, 같은 것을 부르면 같은 객체다. C++는 AbilitySystemComponent::WatchEvents를 쓴다.
//
// 사용 예(Sparks):
//   on Hits.Received(eventData: AbilityScriptEvent) { Flash(eventData.Magnitude); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEventWatch final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEventWatch(Allocator& allocator) noexcept;
    ~AbilityEventWatch() noexcept;

    // 이벤트로 시작하는 능력이 모두 시작한 뒤에 온다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "eventData")
    Event<const AbilityScriptEvent&> received;
};

} // namespace rocks
