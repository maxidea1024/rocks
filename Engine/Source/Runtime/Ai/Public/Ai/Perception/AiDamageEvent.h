#pragma once

#include <Ai/AiTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 피해 사건이다(UE FAIDamageEvent — Docs/Design/AiRuntime 9.13절). Compile이 두 위치 중 하나만
// 유효하면 서로 채우고, 둘 다 무효면 damagedActor 위치를 쓴다.
struct ROCKS_AI_API AiDamageEvent {
    void Compile(World& world) noexcept;

    // damagedActor가 있는지다(UE IsValid).
    bool IsValid() const noexcept {
        return !damagedActor.IsNull();
    }

    // 피해량이다(0도 버리지 않는다 — 자극 strength).
    float amount = 1.0f;
    // 감지 위치다(자극 위치).
    Vec3d location = AiInvalidLocation;
    // 맞은 위치다(자극을 받은 위치).
    Vec3d hitLocation = AiInvalidLocation;
    ObjectHandle damagedActor;
    // 피해를 준 쪽이다(자극의 원천 — 없으면 component가 버린다).
    ObjectHandle instigator;
    Name tag;
};

} // namespace rocks
