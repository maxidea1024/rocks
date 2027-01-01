#pragma once

#include "MaterialSceneParticleCommon.h"

namespace sandbox {

// 장면 PT(sprite 입자 — Docs/Design/Renderer 53.13절 FU13a)다.
//   0줄: facing·alignment·회전·pivot·camera offset마다의 모서리와 velocity.
//   1줄: 머티리얼이 읽는 입자 값, 묶음마다 다른 머티리얼 매개변수, local 공간, tag 컬링.
//   2줄: 겹친 반투명 셋의 정렬 방식과, 메시와 섞인 투명의 물체 우선순위.
//   3줄: 마스크 입자와 뒤쪽 벽에 드리운 그림자.
ParticleSceneCase SpriteSceneCase() noexcept;

// 카메라를 향하고 그림자를 드리우는 정사각형 sprite 하나를 묶음 하나로 더한다. material은
// M_ParticleMasked다. 이 머티리얼이 남기는 반쪽(가로 size/2, 세로 size)의 가운데가 center다. 실패:
// 할당하지 못함.
bool AppendMaskedSceneSprite(rocks::render::RenderInstanceId object,
                             rocks::render::RenderMaterialId material, const rocks::Vec3d& center,
                             float size, ParticleSceneFrame& frame) noexcept;

} // namespace sandbox
