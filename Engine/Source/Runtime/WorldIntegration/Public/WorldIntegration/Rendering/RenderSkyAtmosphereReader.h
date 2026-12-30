#pragma once

#include <RenderData/RenderLightDesc.h>

namespace rocks {

class SkyAtmosphereComponent;

// 대기 컴포넌트의 설정을 렌더러가 쓰는 값으로 바꾼다(Docs/Design/Renderer 28.5절 — UE
// FAtmosphereSetup). 렌더 장면과 조명 굽기(Docs/Design/Ignis 14.10.3절)가 같은 값을 쓴다.
//
// 예(지면에 닿는 햇빛의 투과율):
//   const render::RenderSkyAtmosphereDesc desc = MakeRenderSkyAtmosphereDesc(atmosphere);
//   const Vec3d transmittance = render::ComputeSkyTransmittanceAtGround(desc, towardSun);
ROCKS_WORLDINTEGRATION_API render::RenderSkyAtmosphereDesc
MakeRenderSkyAtmosphereDesc(const SkyAtmosphereComponent& atmosphere) noexcept;

} // namespace rocks
