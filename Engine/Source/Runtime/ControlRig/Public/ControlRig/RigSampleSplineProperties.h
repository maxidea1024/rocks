#pragma once

#include <ControlRig/RigSplineRatio.h>
#include <ControlRig/RigSplineUp.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sample Spline 노드의 속성이다(Docs/Design/ControlRig 15.4절).
ROCKS_STRUCT()
struct RigSampleSplineProperties {
    ROCKS_GENERATED_BODY()

    // Ratio 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Ratio By")
    RigSplineRatio ratioBy = RigSplineRatio::Parameter;
    // Spline이 아니면 Up과 Roll 핀이 생긴다.
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Up Kind")
    RigSplineUp upKind = RigSplineUp::Spline;
};

} // namespace rocks
