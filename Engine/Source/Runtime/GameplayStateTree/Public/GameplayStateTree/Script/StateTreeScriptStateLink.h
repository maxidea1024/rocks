#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeStateLink.h>

namespace rocks {

// 스크립트가 이름으로 부르는 전환 대상이다(UE 스크립트 노드의 FStateTreeStateLink 변수 —
// Docs/Design/StateTree 13.8절). 스크립트 노드의 stateLinks에 둔다.
//
// 사용 예:
//   StateTreeScriptStateLink retreat(allocator);
//   static_cast<void>(retreat.name.TryAppend("Retreat"));
//   retreat.link.linkType = StateTreeTransitionType::GotoState;
//   retreat.link.id = retreatState.id;
//   // Sparks: RequestTransition("Retreat", StateTreeTransitionPriority.High);
ROCKS_STRUCT()
struct StateTreeScriptStateLink {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptStateLink(Allocator& allocator) noexcept : name(allocator) {
    }

    // 스크립트가 부르는 이름이다. 한 노드 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition") String name;
    ROCKS_PROPERTY(Edit, Category = "Transition") StateTreeStateLink link;
};

} // namespace rocks
