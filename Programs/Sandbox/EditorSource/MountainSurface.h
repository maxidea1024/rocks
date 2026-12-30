#pragma once

#include "MountainGrid.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 침식으로 만든 뼈대에 땅의 표면을 입힌다(Docs/Design/Terrain 14.7.5절 TN5g3의 3번).
namespace sandbox::mountain {

// 들판의 낮은 언덕과 바위 비탈의 잔 기복을 더한다. extent는 한 변의 길이(m)다. 실패는
// OutOfMemory뿐이다.
rocks::Result<void> AddMountainRelief(rocks::uint32 seed, float extent, const MountainGrid& grid,
                                      rocks::Array<float>& heights,
                                      rocks::Allocator& allocator) noexcept;

// 가파른 바위를 부수어 흙을 만들고, 흙이 멈추는 기울기가 될 때까지 비탈 아래로 내린다. heights에는
// 흙을 더한 높이(m)가 남고, soil은 쌓인 흙의 두께(m)다. 실패는 OutOfMemory뿐이다.
rocks::Result<void> DepositMountainSoil(const MountainGrid& grid, rocks::Array<float>& heights,
                                        rocks::Array<float>& soil,
                                        rocks::Allocator& allocator) noexcept;

} // namespace sandbox::mountain
