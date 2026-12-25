#pragma once

#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/HeterogeneousVolume.h>

#include "MaterialSceneRadiaTranslucency.h"
#include "MaterialSceneRadiaVolumeImage.h"

// 장면 RG의 이종 볼륨 확인이다(Docs/Design/Renderer 47.5h절). 반투명 상자의 자리에 매질이 고른
// 볼륨을 놓고, 간접광을 켠 그림과 끈 그림의 차이를 되읽은 간접광 볼륨을 광선을 따라 적분한 값과
// 견준다.
namespace sandbox {

rocks::render::RenderHeterogeneousVolumeDesc
RadiaSmokeVolume(rocks::render::RenderMaterialId material) noexcept;

// 이 경우의 설정이다. 이종 볼륨이 없는 경우는 기본값이다.
rocks::render::HeterogeneousVolumeSettings RadiaSmokeSettings(RadiaTranslucencyCase kind) noexcept;

void CheckRadiaSmoke(RadiaTranslucencyCase kind, const rocks::render::ViewDesc& view,
                     const RadiaTranslucencyImages& images,
                     const radia_test::RadiaVolumeImage& volume,
                     RadiaTranslucencyCheckFn check) noexcept;

} // namespace sandbox
