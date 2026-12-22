#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>
#include <RendererShaders/RendererShaderParameters.h>

// 장면 VV(볼륨 머티리얼 voxel화 — Docs/Design/Renderer 40.5i절 VF5)다. 카메라(x 100)가 +X를 보고,
// 균일 height fog에 볼륨 안개를 켜고(원평면 9000 cm, 시간 재투영 끔), 화면 가운데에 Volume 상수
// 머티리얼(M_VolumeConstant) 상자 하나(중심 (2100, 0, 0), 반 크기 300)를 둔다. 하늘은 장면 색
// 0이다.
namespace sandbox {

inline constexpr rocks::uint32 VolumeMaterialSceneRunCount = 4;

// run 종류다: 상자 없음(기준), 상자, 숨긴 상자, local bounds가 같은 상자인 지형 component.
enum class VolumeMaterialSceneMode : rocks::uint8 {
    NoBox,
    Box,
    HiddenBox,
    TerrainBox
};

inline const rocks::Vec3d VolumeMaterialSceneBoxCenter(2100.0, 0.0, 0.0);
inline constexpr double VolumeMaterialSceneBoxHalf = 300.0;
rocks::render::RenderLightDesc VolumeMaterialSceneSun() noexcept;
rocks::render::RenderHeightFogDesc VolumeMaterialSceneFog() noexcept;

// 지형 판의 component다(Renderer 45.2.12절 TNR1d2). world 상자가 메시 상자와 같다. materials와
// lodToMaterial은 packet을 적용할 때까지 빌린다.
rocks::render::TerrainRenderDesc
VolumeMaterialSceneTerrain(rocks::render::RenderHandle heightmap,
                           rocks::Span<const rocks::render::RenderMaterialId> materials,
                           rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// run readback이다: 장면 색(RGBA16Float), view·안개 상수·볼륨 안개 view다.
struct VolumeMaterialSceneReadback {
    explicit VolumeMaterialSceneReadback(rocks::Allocator& allocator) noexcept : color(allocator) {
    }

    bool present = false;
    VolumeMaterialSceneMode mode = VolumeMaterialSceneMode::NoBox;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> color;
    rocks::render::RenderView view;
    rocks::render::HeightFogConstants fogConstants{};
    rocks::render::VolumetricFogView volumetricFog;
};

using VolumeMaterialSceneCheck = void (*)(bool, const char*) noexcept;

// 네 run을 CPU 참조와 대조한다(40.5i절 장면 VV): (1) 상자 run의 가운데 하늘 픽셀이 CPU 열(상자 안
// froxel에 상수 매질)과 장면 Y 허용 오차 안이다, (2) 상자에서 먼 픽셀은 상자 없는 run과 같다, (3)
// 숨긴 상자 run은 상자 없는 run과 같다, (4) 지형 run은 모든 픽셀이 메시 상자
// run과 같다.
void CheckVolumeMaterialScene(
    const VolumeMaterialSceneReadback (&runs)[VolumeMaterialSceneRunCount],
    VolumeMaterialSceneCheck check) noexcept;

} // namespace sandbox
