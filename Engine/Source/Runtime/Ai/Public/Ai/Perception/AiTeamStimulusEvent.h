#pragma once

#include <Ai/AiTypes.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// team 알림 사건이다(UE FAITeamStimulusEvent — Docs/Design/AiRuntime 9.13절): broadcaster가 같은
// team listener에게 적의 마지막 위치를 알린다. Make가 broadcaster 위치·team을 담는다.
struct ROCKS_AI_API AiTeamStimulusEvent {
    // UE 생성자다(range는 cm — 제곱으로 둔다).
    static AiTeamStimulusEvent Make(World& world, ObjectHandle broadcaster, ObjectHandle enemy,
                                    const Vec3d& lastKnownLocation, float range,
                                    float informationAge = 0.0f, float strength = 1.0f) noexcept;

    Vec3d lastKnownLocation = AiInvalidLocation;
    Vec3d broadcastLocation = AiInvalidLocation;
    float rangeSq = 0.0f;
    float informationAge = 0.0f;
    GenericTeamId teamId;
    float strength = 1.0f;
    ObjectHandle broadcaster;
    // 알리는 적이다(자극의 원천).
    ObjectHandle enemy;
};

} // namespace rocks
