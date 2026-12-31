#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 여러 상태를 한 노드로 가리키는 별칭의 속성이다(Docs/Design/AnimationGraph 6.1절, UE
// UAnimStateAliasNode). 별칭에서 나가는 전이는 가리키는 상태마다 있는 것과 같다.
ROCKS_STRUCT()
struct AnimationStateAliasProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationStateAliasProperties(Allocator& allocator) noexcept : states(allocator) {
    }

    // 화면에만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "State Alias") Name name;
    // 모든 상태와 분기점을 가리킨다. 켜면 states를 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State Alias", DisplayName = "All States")
    bool allStates = false;
    // 가리키는 상태와 분기점의 노드 id다. 같은 상태 기계의 것만 가리킨다.
    ROCKS_PROPERTY() Array<Guid> states;
};

} // namespace rocks
