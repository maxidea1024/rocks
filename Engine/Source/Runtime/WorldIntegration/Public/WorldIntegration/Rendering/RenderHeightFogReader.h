#pragma once

#include <RenderData/RenderLightDesc.h>

namespace rocks {

class HeightFogComponent;

// 높이 안개 컴포넌트의 설정을 렌더러가 쓰는 값으로 바꾼다(Docs/Design/Renderer 28.2절 — UE
// FExponentialHeightFogSceneInfo). 렌더 장면과 조명 굽기(Docs/Design/Ignis 14.12.4절)가 같은 값을
// 쓴다. 안개가 보이지 않으면 present가 거짓이다.
//
// 예(하늘에 안개 덮기):
//   const render::RenderHeightFogDesc desc = MakeRenderHeightFogDesc(fog);
//   const auto constants = render::ComputeHeightFogConstants(desc, viewerZ, sun, atmosphere);
ROCKS_WORLDINTEGRATION_API render::RenderHeightFogDesc
MakeRenderHeightFogDesc(const HeightFogComponent& fog) noexcept;

} // namespace rocks
