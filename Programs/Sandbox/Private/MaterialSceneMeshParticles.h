#pragma once

#include "MaterialSceneParticleCommon.h"

namespace sandbox {

// 장면 PX(mesh 입자 — Docs/Design/Renderer 53.13c절 FU13c)다. 메시는 한 변 100 cm cube다.
//   0줄: facing 방식·고정 축·메시 배율과 회전·offset·local 공간마다의 윤곽과 velocity.
//   1줄: 머티리얼이 읽는 입자 값, 섹션마다 다른 머티리얼 값, 입자마다 고른 LOD, 메시 번호로 나눈
//        묶음 둘.
//   2줄: 겹친 반투명 cube 둘의 정렬, 메시 UV와 SubUV.
//   3줄: 마스크 입자와 뒤쪽 벽에 드리운 그림자.
ParticleSceneCase MeshSceneCase() noexcept;

} // namespace sandbox
