#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 경로 추적의 거친 유리가 한 번의 산란으로 되비추고 꺾는 빛의
// 비율이다(Docs/Design/RayScene 12.6절). 경로 추적은 유리의 빛을 이것으로 나눠, 미세면 사이에서
// 여러 번 튕기며 사라진 빛을 돌려준다. 값이 머티리얼과 장면에 매이지 않으므로 한 번만 만든다.
//
// 사용 예:
//   Array<uint32> table(allocator);
//   if (table.TryResize(render::PathGlassEnergyTexels)) {
//       render::BuildPathGlassEnergy(table.View());
//   }
namespace rocks::render {

// 테이블의 칸 수다. 칸 하나의 아래 16 bit가 유리로 들어가는 쪽, 위 16 bit가 나가는 쪽의
// 비율(unorm)이다.
inline constexpr uint32 PathGlassEnergyTexels = 4352;

// 시선의 cos가 noV인 광선에서 거친 유리가 되비추고 꺾는 빛의 비율(0–1)이다. ior는 지나간 쪽 ÷ 온
// 쪽의 굴절률이고, 나가는 광선이면 1보다 작다. F0는 굴절률에서 구한다.
ROCKS_RENDERER_API float PathGlassAlbedoOf(float noV, float roughness, float ior) noexcept;

// 빛을 모두 되비추는 거친 면의 비율(0–1)이다. 두께가 없는 유리판의 반사와 투과가 쓴다.
ROCKS_RENDERER_API float PathMirrorAlbedoOf(float noV, float roughness) noexcept;

// 테이블을 채운다. out은 PathGlassEnergyTexels칸이어야 한다.
ROCKS_RENDERER_API void BuildPathGlassEnergy(Span<uint32> out) noexcept;

} // namespace rocks::render
