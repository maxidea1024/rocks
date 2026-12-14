#pragma once

#include <Ai/Perception/AiPerceptionListener.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// IAiSightTarget::CanBeSeenFrom 문맥이다(UE FCanBeSeenFromContext — Docs/Design/AiRuntime 9.14절).
struct AiCanBeSeenFromContext {
    // 보는 listener 번호와 대상 Actor다(UE SightQueryID).
    AiPerceptionListenerId observerId = InvalidAiPerceptionListenerId;
    ObjectHandle target;
    // 보는 눈 위치다.
    Vec3d observerLocation = Vec3d();
    // trace에서 무시할 Actor(보는 쪽 몸)다.
    ObjectHandle ignoreActor;
    // 앞 판정에서 보였는지다(UE bWasVisible).
    const bool* wasVisible = nullptr;
};

} // namespace rocks
