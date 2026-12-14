#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Actor가 낸 소음 하나다(UE AActor::MakeNoise 인자 — Docs/Design/AiRuntime 8.20절).
// Actor::MakeNoise가 채워 World 소음 처리기(World::SetNoiseHandler)에 넘긴다. AI perception의
// hearing 감각이 처리기를 건다(AiRuntime AI5).
struct ActorNoise {
    // 소리를 낸 Actor다.
    ObjectHandle noiseMaker;
    // 소음의 원인(보통 Pawn — UE NoiseInstigator)이다.
    ObjectHandle instigator;
    // 소음 위치다(cm, world).
    Vec3d location = Vec3d::Zero();
    // 소리 크기다(0 이상 유한 — hearing 범위에 곱한다).
    float loudness = 1.0f;
    // 최대 전달 거리다(cm, 0 = 감각 설정 범위).
    float maxRange = 0.0f;
    // 소음 분류다(None 가능 — UE Tag).
    Name tag;
};

// World 소음 처리기 함수다(context는 등록할 때 넘긴 값). 처리기는 값을 복사하거나 바로 처리한다.
using NoiseHandler = void (*)(void* context, const ActorNoise& noise) noexcept;

} // namespace rocks
