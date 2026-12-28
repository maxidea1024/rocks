#pragma once

#include "BakeSurfaceGrid.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

struct BakeSurfaceChannels;

} // namespace rocks

namespace rocks::bake_surface {

// 바깥으로 채우는 겹 수다(bilinear 발자국과 라이트맵 texel 둘 간격 — Docs/Design/Ignis 14.9.5절).
inline constexpr uint32 BakeSurfaceFillLayers = 4;

// 주인 없는 texel을 바깥으로 BakeSurfaceFillLayers겹 채운다. 겹마다 앞 겹까지 찬 8-이웃 값의
// 평균(행 우선 순서로 더함)이고 같은 겹의 값은 읽지 않는다. 채운 texel의 주인은
// FilledBakeTexelOwner로 바뀐다(grid의 평가 목록은 더 쓰지 않는다). channels는 한 변이 grid.side인
// 채널만 채운다. 노멀 평균은 정규화하지 않는다. 결정적 부동소수 환경을 안에서 연다.
// 오류: 할당 실패.
ROCKS_IGNIS_API Result<void> FillBakeSurfaceNeighbors(Allocator& allocator, BakeSurfaceGrid& grid,
                                                      BakeSurfaceChannels& channels) noexcept;

} // namespace rocks::bake_surface
