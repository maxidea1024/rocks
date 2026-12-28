#pragma once

#include <ControlRig/RigPoleKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// Two Bone IK 노드의 속성이다(Docs/Design/ControlRig 13.6절).
ROCKS_STRUCT()
struct RigTwoBoneIkProperties {
    ROCKS_GENERATED_BODY()

    // 끝 요소가 있다. 끄면 End 핀이 없어지고 Lower Length를 적어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Has End") bool hasEnd = true;
    // 어느 쪽으로 굽을지를 정하는 법이다. Current가 아니면 Pole 핀이 생긴다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole Kind")
    RigPoleKind poleKind = RigPoleKind::Current;
    // 켜면 Pole Space 핀이 생기고, Pole의 값은 그 요소를 기준으로 한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole In Space")
    bool isPoleInSpace = false;
    // 켜면 목표가 멀 때 두 마디를 늘인다. Stretch Start와 Maximum Stretch 핀이 생긴다.
    ROCKS_PROPERTY(Edit, Category = "Stretch", DisplayName = "Allows Stretch")
    bool allowsStretch = false;
};

} // namespace rocks
