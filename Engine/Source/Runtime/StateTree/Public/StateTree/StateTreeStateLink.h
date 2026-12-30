#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 전환 대상이다(UE FStateTreeStateLink — Docs/Design/StateTree 3.5절). GotoState만 id(대상 상태
// id)를 쓴다. UE의 Name은 편집 표시라 두지 않는다.
//
// 사용 예:
//   StateTreeStateLink link;
//   link.linkType = StateTreeTransitionType::GotoState;
//   link.id = targetState.id;
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeStateLink {
    ROCKS_GENERATED_BODY()

    // 대상 종류다(UE LinkType).
    ROCKS_PROPERTY(Edit, Category = "Transition")
    StateTreeTransitionType linkType = StateTreeTransitionType::None;
    // GotoState 대상 상태 id다(UE ID).
    ROCKS_PROPERTY(Edit, Category = "Transition") Guid id;
};

} // namespace rocks
