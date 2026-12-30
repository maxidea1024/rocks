#pragma once

#include <RenderData/RenderLightDesc.h>

namespace rocks {

class DirectionalLightComponent;
class SkyLightComponent;
class VolumetricCloudComponent;

// 볼륨 구름과 광원의 구름 설정을 렌더러가 쓰는 값으로 바꾼다(Docs/Design/Renderer 44.5a·44.5d·
// 44.5e절). 렌더 장면과 하늘 굽기(Docs/Design/Ignis 14.13절)가 같은 값을 쓴다.
//
// 예:
//   render::RenderVolumetricCloudDesc desc = MakeRenderVolumetricCloudDesc(cloud);
//   FillRenderCloudLight(sun, sunDesc);
//   FillRenderCloudAmbientOcclusion(skyLight, skyDesc);

// 구름 컴포넌트의 값이다. 숨긴 구름은 present가 거짓이다. 머티리얼 handle은 비어 있다(렌더 장면이
// 채운다).
ROCKS_WORLDINTEGRATION_API render::RenderVolumetricCloudDesc
MakeRenderVolumetricCloudDesc(const VolumetricCloudComponent& cloud) noexcept;

// 구름 산란 배율, 구름 그림자 맵, 구름에 드리우는 그림자 칸만 채운다.
ROCKS_WORLDINTEGRATION_API void FillRenderCloudLight(const DirectionalLightComponent& sun,
                                                     render::RenderLightDesc& desc) noexcept;

// 구름 sky AO 칸만 채운다.
ROCKS_WORLDINTEGRATION_API void
FillRenderCloudAmbientOcclusion(const SkyLightComponent& sky,
                                render::RenderSkyLightDesc& desc) noexcept;

} // namespace rocks
