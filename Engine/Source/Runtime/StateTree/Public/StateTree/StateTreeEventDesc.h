#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 기다리는 event의 서술이다(UE FStateTreeEventDesc — Docs/Design/StateTree 9.2절). OnEvent 전환과
// 상태의 필요 event가 쓴다. 태그와 payload 형식 가운데 하나는 있어야 한다. 둘 다 있으면 둘 다
// 맞아야 한다.
//
// 사용 예:
//   transition->trigger = StateTreeTransitionTrigger::OnEvent;
//   transition->requiredEvent.tag = damagedTag;
//   transition->requiredEvent.payloadType = GeneratedType<DamageInfo>::Id();
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeEventDesc {
    ROCKS_GENERATED_BODY()

    // 이 태그이거나 그 하위 태그인 event를 받는다(UE Tag — 비면 태그를 보지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Event") tags::Tag tag;
    // 이 struct이거나 그 파생을 payload로 가진 event를 받는다(UE PayloadStruct — 비면 payload를
    // 보지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Event") Guid payloadType;
    // 전환 요청이 이 event로 고르기에 성공하면 대기열에서 뺀다(UE bConsumeEventOnSelect). 끄면 같은
    // 판정의 다른 전환과 상태도 그 event를 쓴다. Start가 고른 시작 상태의 event는 빼지 않으므로 첫
    // Tick의 전환이 다시 쓴다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Event") bool consumeEventOnSelect = true;

    // 태그도 payload 형식도 없는지다(컴파일이 거부한다).
    bool IsEmpty() const noexcept {
        return tag.id == Guid{} && payloadType == Guid{};
    }
};

} // namespace rocks
