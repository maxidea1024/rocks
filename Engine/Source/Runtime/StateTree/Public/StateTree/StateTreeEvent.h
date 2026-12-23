#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTree event 하나다(UE FStateTreeEvent — Docs/Design/StateTree 9.2절). 노드와 게임 코드가
// StateTreeExecutionContext::SendEvent로 보내고, OnEvent 전환과 상태의 필요 event가 태그와 payload
// 형식으로 고른다. 보낸 뒤에는 바뀌지 않는다(SRD63). 노드는 binding으로 멤버를 읽는다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeEvent {
    ROCKS_GENERATED_BODY()

    // 종류다(UE Tag — 비면 payload로만 고른다).
    ROCKS_PROPERTY() tags::Tag tag;
    // 함께 보내는 값이다(UE Payload — 비어도 된다).
    ROCKS_PROPERTY() InstancedStruct<> payload;
    // 보낸 쪽 이름이다(UE Origin — 진단과 판정용, 비어도 된다).
    ROCKS_PROPERTY() Name origin;
};

} // namespace rocks
