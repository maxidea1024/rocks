#pragma once

#include <ControlRig/RigChainAlignment.h>
#include <ControlRig/RigTargetKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// Fit Chain On Curve 노드의 속성이다(Docs/Design/ControlRig 14.1절).
ROCKS_STRUCT()
struct RigFitChainProperties {
    ROCKS_GENERATED_BODY()

    // 사슬의 길이와 곡선의 길이가 다를 때 마디를 늘일지다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Alignment")
    RigChainAlignment alignment = RigChainAlignment::Stretched;
    // Pole 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole Kind")
    RigTargetKind poleKind = RigTargetKind::Position;
    // 켜면 Pole Space 핀이 생기고, Pole의 값은 그 요소를 기준으로 한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole In Space")
    bool isPoleInSpace = false;
};

} // namespace rocks
