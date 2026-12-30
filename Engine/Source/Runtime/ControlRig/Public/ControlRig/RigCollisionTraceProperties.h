#pragma once

#include <Collision/CollisionTraceFilter.h>
#include <Meta/Annotations.h>

namespace rocks {

// Line Trace와 Sphere Trace 노드의 속성이다(Docs/Design/ControlRig 17.3절). filter가 고르는 핀을
// 정한다.
ROCKS_STRUCT()
struct RigCollisionTraceProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Trace",
                   Help = "How the trace selects the objects that it can hit.")
    CollisionTraceFilter filter = CollisionTraceFilter::Channel;
    ROCKS_PROPERTY(Edit, Category = "Trace",
                   Help =
                       "Tests triangle meshes instead of simple collision shapes. Turn it off to "
                       "match the collision that blocks movement.")
    bool traceComplex = true;
};

} // namespace rocks
