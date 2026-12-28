#pragma once

#include "BakeTexture.h"

// 텍스처 표본 함수다(Docs/Design/Ignis 14.9.4절 "표본"·"mip 방식" — D3D11.3 명세 7.18절 규칙).
// 좌표와 무게는 binary64로 계산하고 texel 섞기는 float로 한다. 좌표 성분은 종류마다 Texture2D (u,
// v), TextureCube 방향, Texture2DArray (u, v, 층), TextureCubeArray (방향, cube 번호), Texture3D
// (u, v, w)다.
//
// 유한하지 않은 좌표: NaN은 0이다. 무한대는 Clamp면 그쪽 가장자리, Border면 Border 색, Wrap·
// Mirror면 0이다. 층은 가장 가까운 정수(0.5는 짝수 쪽)를 범위 안으로 자른다.
//
// 사용 예:
//   const double lod = BakeTextureLod(texture, uv, ddx, ddy);
//   const LinearColor color = SampleBakeTexture(texture, texture.sampler, uv, lod);
//
// 스레드: 자료를 읽기만 한다. 미분·좌표 계산의 결과가 기계마다 같으려면 결정적 부동소수 환경에서
// 부른다(평가 작업이 이미 그 안이다).
namespace rocks::bake_texture {

// 표본점 좌표 성분 수의 상한이다(TextureCubeArray).
inline constexpr uint32 MaxBakeTextureCoordinates = 4;

// 화면 미분에서 mip 수준 λ를 구한다(자르기 전 — 미분이 0이면 −∞): log2(max(‖ddx · 크기‖, ‖ddy ·
// 크기‖)), 크기는 mip 0이다. 배열은 (u, v)만, cube는 고른 면 좌표의 미분과 한 변의 반을 쓴다. ddx·
// ddy의 성분 수는 배열이면 2, cube와 Texture3D면 3이다. 유한하지 않은 미분이면 NaN일 수 있다.
ROCKS_IGNIS_API double BakeTextureLod(const BakeTexture& texture, const float* coordinates,
                                      const float* ddx, const float* ddy) noexcept;

// 수준 lod에서 표본한다. lod는 [0, mip 수 − 1]로 자르고 NaN은 0이다. 점 mip은 lod + 0.5의 내림이다.
// texture에는 mip이 하나 이상 있어야 한다.
ROCKS_IGNIS_API LinearColor SampleBakeTexture(const BakeTexture& texture,
                                              const BakeTextureSampler& sampler,
                                              const float* coordinates, double lod) noexcept;

// mip 0의 선형 발자국 네 texel에서 채널 channel(0–3 = R·G·B·A)을 모은다. 순서는 D3D의 (x0, y1),
// (x1, y1), (x1, y0), (x0, y0)이고 filter와 관계없다. Texture3D는 gather가 없다(부르지 않는다).
ROCKS_IGNIS_API LinearColor GatherBakeTexture(const BakeTexture& texture,
                                              const BakeTextureSampler& sampler,
                                              const float* coordinates, uint32 channel) noexcept;

} // namespace rocks::bake_texture
