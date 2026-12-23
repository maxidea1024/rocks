#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Texture/BakeCubePoint.h>
#include <IgnisCore/Texture/BakeTextureFilter.h>

// cube 텍스처의 면 배치와 이음매 없는 표본이다(Docs/Design/Ignis 14.8.4절 하늘 다시 표본, 14.9.4절
// "표본"). 하늘 다시 표본, 머티리얼 cube 표본, 하늘 맵(14.10.7절)이 함께 쓴다. 면 순서는
// +X·−X·+Y·−Y·+Z·−Z다(UE·D3D).
//
// 사용 예:
//   const BakeCubePoint point = BakeCubePointOf(direction);
//   const LinearColor color =
//       SampleBakeCubeMip(texels, size, point, BakeTextureFilter::Bilinear);
namespace rocks::bake_texture {

inline constexpr uint32 BakeCubeFaces = 6;

// 면 face의 [−1, 1] 좌표 (u, v)가 가리키는 방향이다(길이는 1이 아니다 — UE GetCubemapVector).
ROCKS_IGNISCORE_API Vec3d BakeCubeDirection(uint32 face, double u, double v) noexcept;

// 벡터를 면 face의 축으로 옮긴다: (sc, tc, ma). 면 안 방향이면 면 좌표는 (sc / ma, tc / ma)다.
// 선형이라 방향의 미분에도 쓴다.
ROCKS_IGNISCORE_API Vec3d BakeCubeFaceAxes(uint32 face, const Vec3d& vector) noexcept;

// 방향이 닿는 면과 좌표다. 절댓값이 가장 큰 축이고, 같으면 Z, Y, X 순으로 고른다(D3D 규칙). 길이가
// 0이거나 유한하지 않은 방향은 면 0의 가운데다.
ROCKS_IGNISCORE_API BakeCubePoint BakeCubePointOf(const Vec3d& direction) noexcept;

// 한 변 size인 여섯 면(faces — 면 순, 행 우선)에서 면 face의 texel (x, y)를 읽는다. 번호는 면 밖 한
// 칸까지 받는다: 한 축만 밖이면 이웃 면의 가장자리 texel, 두 축 모두 밖(꼭짓점)이면 세 면 꼭짓점
// texel의 평균이다(D3D10 이후 이음매 없는 필터).
ROCKS_IGNISCORE_API LinearColor FetchBakeCubeTexel(const LinearColor* faces, uint32 size,
                                                   uint32 face, int64 x, int64 y) noexcept;

// 여섯 면에서 point를 읽는다. filter가 Point면 가장 가까운 texel, 아니면 bilinear다.
ROCKS_IGNISCORE_API LinearColor SampleBakeCubeMip(const LinearColor* faces, uint32 size,
                                                  const BakeCubePoint& point,
                                                  BakeTextureFilter filter) noexcept;

} // namespace rocks::bake_texture
