#pragma once

#include <ControlRig/RigSplineFrames.h>
#include <ControlRig/RigSplinePointType.h>
#include <ControlRig/RigSplineType.h>
#include <Meta/Annotations.h>

namespace rocks {

// Make Spline 노드의 속성이다(Docs/Design/ControlRig 15.3절).
ROCKS_STRUCT()
struct RigMakeSplineProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Spline", DisplayName = "Point Type")
    RigSplinePointType pointType = RigSplinePointType::Transform;
    ROCKS_PROPERTY(Edit, Category = "Spline", DisplayName = "Spline Type")
    RigSplineType splineType = RigSplineType::Hermite;
    // 마지막 조절점을 첫 조절점에 잇는다.
    ROCKS_PROPERTY(Edit, Category = "Spline", DisplayName = "Closed")
    bool isClosed = false;
    ROCKS_PROPERTY(Edit, Category = "Spline", DisplayName = "Frames")
    RigSplineFrames frames = RigSplineFrames::UpAxis;
    // 켜면 Rest Points, Compression, Stretch 핀이 생긴다.
    ROCKS_PROPERTY(Edit, Category = "Length", DisplayName = "Limit Length")
    bool limitsLength = false;
};

} // namespace rocks
