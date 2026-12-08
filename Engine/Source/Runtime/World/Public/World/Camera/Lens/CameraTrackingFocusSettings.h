#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class Actor;

// 추적 초점 설정이다(UE FCameraTrackingFocusSettings — 37.11.1절). 초점 점은 actorToTrack이 있으면
// 그 Actor Transform으로 옮긴 relativeOffset, 없으면 월드 점 relativeOffset이다(cm).
ROCKS_STRUCT()
struct CameraTrackingFocusSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Tracking Focus",
                   Help = "Focus distance follows this actor's location.")
    WeakObjectRef<Actor> actorToTrack;
    ROCKS_PROPERTY(Edit, Category = "Tracking Focus",
                   Help = "Offset from the tracked actor, or a world point without an actor (cm).")
    Vec3d relativeOffset;
};

} // namespace rocks
