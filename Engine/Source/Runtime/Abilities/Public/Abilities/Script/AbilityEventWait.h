#pragma once

#include <Abilities/AbilityEventData.h>
#include <Abilities/Script/AbilityScriptEvent.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitEvent가 주는 기다리기다(Docs/Design/Abilities 9.5절).
//
// 사용 예(Sparks — 칼이 닿는 순간을 애니메이션이 알린다):
//   let swing = WaitEvent(Tag("Event.SwingHit"), false, null, true);
//   await swing.Finished;
//   let heard = swing ?? return;
//   if (!heard.WasCancelled()) { _ = ApplyEffectTo(heard.Event().Target, "Damage"); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEventWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEventWait(Allocator& allocator) noexcept;
    ~AbilityEventWait() noexcept;

    // 마지막 이벤트다. 없으면 비었다. 이벤트에 실린 대상 목록은 부를 때마다 새로 만든다. 한 번 듣는
    // 기다리기면 능력의 이번 시작이 끝날 때까지, 계속 듣는 것이면 다음 스크립트 단계까지 산다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Event")
    AbilityScriptEvent LastEvent() const noexcept;

    // 지난번에 꺼낸 뒤의 것이다.
    ROCKS_FUNCTION(ScriptCallable) Array<AbilityScriptEvent> TakeEvents() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AbilityEventData> results_;
};

} // namespace rocks
