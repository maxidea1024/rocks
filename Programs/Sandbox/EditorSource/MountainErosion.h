#pragma once

#include "MountainGrid.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 산맥의 뼈대를 만든다(Docs/Design/Terrain 14.7.5절 TN5g3의 1·2번). 성긴 격자에서 시작해 두 배씩
// 촘촘한 격자로 옮기며, 단계마다 솟는 땅과 하천이 깎는 땅의 균형을 푼다:
//   ∂z/∂t = U − K · √A · S + D · ∇²z   (A = 물이 모인 넓이, S = 물길의 기울기)
// 마지막 항은 흙이 흘러내려 비탈이 고르게 되는 정도다.
// 물길 아래쪽부터 음해법으로 풀어 시간 간격을 크게 잡는다. 물길의 기울기가 곳마다 다른 한계를
// 넘으면 무너진다.
namespace sandbox::mountain {

// 가장 성긴 격자의 한 변 정점 수다. 단계 n의 격자는 (BaseSize − 1) · 2ⁿ + 1이다.
inline constexpr rocks::int32 MountainBaseSize = 127;
inline constexpr rocks::int32 MountainMaxLevels = 4;

// 한 변이 extent(m)인 땅을 levels 단계(1–MountainMaxLevels)까지 푼다. heights는 마지막 격자의
// 높이(m)다. 실패는 OutOfMemory뿐이다.
rocks::Result<void> ErodeMountain(rocks::uint32 seed, float extent, rocks::int32 levels,
                                  MountainGrid& grid, rocks::Array<float>& heights,
                                  rocks::Allocator& allocator) noexcept;

// 자리(x, y)(m)가 솟는 정도다([0, 1.5] 안팎, 산줄기가 크고 땅의 가장자리는 0).
float MountainUplift(float x, float y, float extent, rocks::uint32 seed) noexcept;

} // namespace sandbox::mountain
