#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>

// 앵커 frame 값 타입이다(World.h의 앵커 API와 재생성 기록 ActorRegeneration.h가 함께 쓴다 —
// Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.75절 c6a-D3).
namespace rocks {

// 앵커 frame이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d2 — 중첩 prefab 경로
// transform의 합성). 앵커를 가진 component의 월드 행렬 = 상대 × matrix × 앵커 × 부모 frame이다.
// matrix는 행렬 곱이라 비균일 scale 아래 회전의 shear도 그대로 정확하고, components는 같은 사슬의
// 성분별 합성(UE FTransform::Multiply — shear를 버린다)이라 WorldScale3D·WorldQuaternion 같은 성분
// 값이 쓴다. 그래서 shear가 있는 frame 아래의 WorldScale3D·WorldQuaternion은 월드 행렬을 분해한
// 값이 아니다 — 행렬을 쓰는 쪽(렌더)과 성분을 쓰는 쪽(물리·오디오 등)이 shear만큼 다를 수 있고,
// 이는 부모 사슬의 성분별 합성과 같은 정책이다(UE와 같다). MakeComponentAnchorFrame으로 만든다(두
// 값이 같은 사슬에서 온다). 기본값은 항등이다.
struct ComponentAnchorFrame {
    Mat4d matrix;
    Transform components;
    // 사슬이 비었거나 모두 항등이었다(World는 항목을 두지 않는다).
    bool identity = true;
};

} // namespace rocks
