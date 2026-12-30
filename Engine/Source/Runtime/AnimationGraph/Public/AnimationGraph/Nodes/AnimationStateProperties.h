#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상태 기계 안의 상태 하나의 속성이다(Docs/Design/AnimationGraph 6.1절, UE UAnimStateNode).
ROCKS_STRUCT()
struct AnimationStateProperties {
    ROCKS_GENERATED_BODY()

    // 한 상태 기계 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State") Name name;
    // 아직 사라지지 않은 상태로 돌아올 때도 처음부터 재생한다.
    ROCKS_PROPERTY(Edit, Category = "State", DisplayName = "Always Reset On Entry")
    bool alwaysResetOnEntry = false;

    // 컴포넌트의 이벤트로 나가는 이름이다. 비우면 내지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Events", DisplayName = "Entered Event") Name enteredEvent;
    ROCKS_PROPERTY(Edit, Category = "Events", DisplayName = "Exited Event") Name exitedEvent;
    ROCKS_PROPERTY(Edit, Category = "Events", DisplayName = "Fully Blended In Event")
    Name fullyBlendedInEvent;
    ROCKS_PROPERTY(Edit, Category = "Events", DisplayName = "Fully Blended Out Event")
    Name fullyBlendedOutEvent;
};

} // namespace rocks
