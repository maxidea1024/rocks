#pragma once

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 거리장이 그림자 경계의 texel을 나누는 수(한 변)다(Docs/Design/Ignis 14.11.7절 — UE
// TextureMapping.cpp의 UpsampleFactor). texel이 장면에서 클수록 크고 늘 홀수(1–13)다. 품질마다 최소
// 3이나 5이며, 쓸 수 있는 삼각형이 하나도 없는 할당만 1이다.
//
// 인자: allocation은 scene.allocations 번호다.
ROCKS_IGNISCORE_API uint32 MeasureBakeShadowUpsample(const BakeScene& scene,
                                                     uint32 allocation) noexcept;

} // namespace rocks::ignis
