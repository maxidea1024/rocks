#pragma once

#include "MaterialSceneParticleCommon.h"

namespace sandbox {

// 장면 PB(ribbon 입자 — Docs/Design/Renderer 53.13b절 FU13b)다.
//   0줄: facing 방식·비틀림·폭·local 공간·여러 장 단면마다의 모서리와 velocity.
//   1줄: UV 분포와 덮어쓰기, 입자 값 보간, 리본 둘의 묶음, 곡선 나눔.
//   2줄: 겹친 반투명 리본 둘의 순서와, 접힌 리본의 그리는 방향.
//   3줄: 마스크 리본과 뒤쪽 벽에 드리운 그림자.
ParticleSceneCase RibbonSceneCase() noexcept;

} // namespace sandbox
