#pragma once

#include "MaterialSceneParticleCommon.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/VolumetricFog.h>
#include <RendererShaders/RendererShaderParameters.h>

// 장면 VV(볼륨 머티리얼 voxel화 — Docs/Design/Renderer 40.5i절 VF5)다. 카메라(x 100)가 +X를 보고,
// 균일 height fog에 볼륨 안개를 켜고(원평면 9000 cm, 시간 재투영 끔), 화면 가운데에 Volume 상수
// 머티리얼(M_VolumeConstant) 상자 하나(중심 (2100, 0, 0), 반 크기 300)를 둔다. 하늘은 장면 색
// 0이다. 입자 run(53.13d절 FU13d)은 상자 대신 Volume 머티리얼(M_VolumeParticle) 입자를 둔다.
namespace sandbox {

inline constexpr rocks::uint32 VolumeMaterialSceneRunCount = 6;

// run 종류다: 상자 없음(기준), 상자, 숨긴 상자, sprite 입자 둘, 상자와 bounds가 같은 mesh 입자,
// local bounds가 같은 상자인 지형 component.
enum class VolumeMaterialSceneMode : rocks::uint8 {
    NoBox,
    Box,
    HiddenBox,
    Sprites,
    MeshParticle,
    TerrainBox
};

inline const rocks::Vec3d VolumeMaterialSceneBoxCenter(2100.0, 0.0, 0.0);
inline constexpr double VolumeMaterialSceneBoxHalf = 300.0;

// 입자를 그리는 run인지다.
bool VolumeMaterialSceneUsesParticles(VolumeMaterialSceneMode mode) noexcept;

// 입자 run의 물체와 그 프레임의 입자다. material은 M_VolumeParticle, mesh는 메시 입자가 쓰는
// cube다. 할당하지 못하면 거짓이다.
rocks::render::RenderInstanceDesc
VolumeMaterialSceneParticleObject(VolumeMaterialSceneMode mode) noexcept;
bool BuildVolumeMaterialSceneParticles(VolumeMaterialSceneMode mode,
                                       rocks::render::RenderInstanceId object,
                                       rocks::render::RenderMaterialId material,
                                       rocks::render::RenderMeshId mesh,
                                       ParticleSceneFrame& frame) noexcept;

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

// run들을 CPU 참조와 대조한다(40.5i절 장면 VV): (1) 상자 run의 가운데 하늘 픽셀이 CPU 열(상자 안
// froxel에 상수 매질)과 장면 Y 허용 오차 안이다, (2) 상자에서 먼 픽셀은 상자 없는 run과 같다, (3)
// 숨긴 상자 run은 상자 없는 run과 같다, (4) sprite run은 화면 전체가 구 둘을 채운 CPU 격자와
// 같다(발광은 UV가 0인 값과 1인 값 사이이고 오른쪽이 밝다), (5) mesh 입자 run의 가운데 픽셀은 입자
// 색 기본값(흰색) 매질로 채운 상자의 CPU 열과 같다, (6) 지형 run은 모든 픽셀이 메시 상자
// run과 같다.
void CheckVolumeMaterialScene(
    const VolumeMaterialSceneReadback (&runs)[VolumeMaterialSceneRunCount],
    VolumeMaterialSceneCheck check) noexcept;

} // namespace sandbox
