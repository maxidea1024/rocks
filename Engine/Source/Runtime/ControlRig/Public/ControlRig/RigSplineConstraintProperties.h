#pragma once

#include <ControlRig/RigChainAlignment.h>
#include <ControlRig/RigSplineRatio.h>
#include <Meta/Annotations.h>

namespace rocks {

// Spline Constraint 노드의 속성이다(Docs/Design/ControlRig 15.5절).
ROCKS_STRUCT()
struct RigSplineConstraintProperties {
    ROCKS_GENERATED_BODY()

    // 사슬의 길이와 스플라인의 길이가 다를 때 마디를 늘일지다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Alignment")
    RigChainAlignment alignment = RigChainAlignment::Stretched;
    // Minimum과 Maximum 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Ratio By")
    RigSplineRatio ratioBy = RigSplineRatio::Parameter;
};

} // namespace rocks
