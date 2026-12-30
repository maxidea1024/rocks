#pragma once

#include <Ai/AiTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 소음 사건이다(UE FAINoiseEvent — Docs/Design/AiRuntime 9.13절). Compile이 instigator의 team을
// 담고 위치가 무효면 instigator 위치를 쓴다.
struct ROCKS_AI_API AiNoiseEvent {
    // instigator의 team과 위치(무효일 때)를 채운다(UE Compile).
    void Compile(World& world) noexcept;

    // 소음 위치다(무효면 instigator 위치).
    Vec3d location = AiInvalidLocation;
    // 크기다(듣는 범위 제곱·maxRange에 곱한다).
    float loudness = 1.0f;
    // 최대 거리(cm)다(0이면 listener 범위만).
    float maxRange = 0.0f;
    // 소음을 낸 Actor다(자극의 원천).
    ObjectHandle instigator;
    Name tag;
    GenericTeamId teamId;
};

} // namespace rocks
