#pragma once

#include "MaterialSceneSplineMesh.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/VolumetricCloud.h>

// 장면 VS(가상 그림자 — Docs/Design/VirtualShadows 8.9절)다. 같은 장면을 그림자 atlas와 가상
// 그림자로 그려 견준다. 해상도와 거르기가 달라 화소가 같을 수는 없으므로 그림자의 안쪽과 바깥쪽을
// 본다.
//
// 화소마다 몫 = (그림 − 광원 없는 그림) ÷ (그림자 없는 그림 − 광원 없는 그림)을 구한다. 빛 가운데
// 막히지 않고 온 비율이라 표면이든 안개든 같은 식이다.
//
// 부분마다 그림자를 읽는 셰이더가 다르다. 부분마다 렌더러를 새로 열고, 광원을 차례로 하나씩 켠다.
//
// 구름과 하늘의 부분(IsWideVirtualShadowScenePart)은 크기가 km다. 카메라 위의 큰 판이 y < 0인 쪽의
// 해를 막는다. 해의 방향에 y가 없어 그늘의 경계는 카메라를 지나는 평면 y = 0이다. 판은 그림자만
// 드리우고 화면에는 나오지 않는다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId VirtualShadowSceneId{90, 1, 0};
inline constexpr rocks::IntVec2 VirtualShadowSceneSize{240, 180};

enum class VirtualShadowScenePart : rocks::uint8 {
    // 그림자를 드리우는 물체 여덟과 메시 바닥이다.
    Objects,
    // 지형 바닥에 떠 있는 산마루 지형과 상자들이다.
    Terrain,
    // 바닥 위의 반투명 판 셋(VirtualShadowScenePlate)이다. 빛을 판만 받는다.
    Translucent,
    // 물이다. 빛을 물만 받는다.
    Water,
    // 바닥에 깔린 볼륨 안개다. 빛을 안개만 받는다.
    Fog,
    // 바닥에 깔린 이종 볼륨이다. 빛을 볼륨만 받는다.
    Volume,
    // 바닥의 반은 여러 겹 재질, 반은 Toon이다. 여러 겹 저장이 있는 장치와 콘텐츠에서만 그린다.
    Layered,
    // 카메라 위의 구름이다.
    Cloud,
    // 대기 밖에서 내려다본 대기다. 화소마다 적분한다.
    Sky,
    // 대기 안에서 올려다본 하늘이다. 화면마다 만드는 LUT를 읽는다.
    SkyView,
    // 하늘빛 capture에 찍힌 구름이다. 해를 등진 벽이 받는 하늘빛으로 본다.
    CloudCapture,
    Count
};

inline constexpr rocks::uint32 VirtualShadowSceneParts =
    static_cast<rocks::uint32>(VirtualShadowScenePart::Count);

const char* VirtualShadowScenePartName(VirtualShadowScenePart part) noexcept;
// 구름과 하늘의 부분인가다.
bool IsWideVirtualShadowScenePart(VirtualShadowScenePart part) noexcept;

// Objects 부분에서 그림자를 드리우는 물체다. 다른 부분은 같은 여덟 자리에 상자를 둔다.
enum class VirtualShadowSceneObject : rocks::uint8 {
    Static,
    Masked,
    // 머티리얼이 월드 공간에서 정점을 민다.
    WorldOffset,
    // 머티리얼이 뷰 공간에서 정점을 민다. 그림자 pass의 뷰는 광원의 뷰다.
    ViewOffset,
    Skinned,
    Spline,
    Polyte,
    Particles,
    Count
};

inline constexpr rocks::uint32 VirtualShadowSceneObjects =
    static_cast<rocks::uint32>(VirtualShadowSceneObject::Count);

enum class VirtualShadowScenePlate : rocks::uint8 {
    // 화소에서 조명한다.
    PerPixel,
    // 정점에서 조명한다. 정점이 촘촘한 판을 쓴다.
    PerVertex,
    // 조명 부피를 읽는다.
    LightingVolume,
    Count
};

inline constexpr rocks::uint32 VirtualShadowScenePlates =
    static_cast<rocks::uint32>(VirtualShadowScenePlate::Count);

// 광원 넷이다: 방향광, spot, point, rect.
inline constexpr rocks::uint32 VirtualShadowSceneLights = 4;
// 부분이 차례로 켜는 광원의 수다. 구름과 하늘의 부분은 방향광 하나다.
rocks::uint32 VirtualShadowSceneLightCount(VirtualShadowScenePart part) noexcept;
// 그림 하나를 그리는 프레임의 수다. 지난 프레임의 표를 읽는 부분은 여럿이다.
rocks::uint32 VirtualShadowSceneFrames(VirtualShadowScenePart part) noexcept;

// 광원 하나를 그리는 방법이다.
enum class VirtualShadowSceneShadow : rocks::uint8 {
    None,
    Atlas,
    Virtual,
    Count
};

inline constexpr rocks::uint32 VirtualShadowSceneShadows =
    static_cast<rocks::uint32>(VirtualShadowSceneShadow::Count);

// 물체 index의 중심이다.
rocks::Vec3d VirtualShadowSceneCenter(VirtualShadowScenePart part, rocks::uint32 index) noexcept;
// 한 변 100 cm인 cube를 물체 index의 상자로 바꾼다.
rocks::Mat4d VirtualShadowSceneBox(VirtualShadowScenePart part, rocks::uint32 index) noexcept;
// 한 변 100 cm인 cube를 바닥으로 바꾼다. 물이 있는 부분의 바닥은 물 아래에 있다.
rocks::Mat4d VirtualShadowSceneFloor(VirtualShadowScenePart part) noexcept;
// 한 변 100 cm인 cube를 Layered 부분의 바닥 반쪽으로 바꾼다. 0은 y < 0인 쪽이다.
rocks::Mat4d VirtualShadowSceneHalfFloor(rocks::uint32 side) noexcept;
// 한 변 100 cm인 cube를 구름과 하늘의 부분에서 해를 막는 판으로 바꾼다.
rocks::Mat4d VirtualShadowSceneRoof(VirtualShadowScenePart part) noexcept;
// 한 변 100 cm인 cube를 CloudCapture 부분의 기둥으로 바꾼다. 모서리가 카메라 쪽이라, 화면 아래쪽의
// 왼쪽 반은 -Y를 보는 면이고 오른쪽 반은 +Y를 보는 면이다. 두 면 모두 해를 등진다.
rocks::Mat4d VirtualShadowSceneCapturePillar() noexcept;
// 한 변 100 cm인 cube를 물로 바꾼다. 윗면은 z = 0이다.
rocks::Mat4d VirtualShadowSceneWater() noexcept;
// 한 변 100 cm인 판(윗면이 +Z)을 바닥 위의 판으로 바꾼다.
rocks::Mat4d VirtualShadowScenePlateTransform(rocks::uint32 plate) noexcept;

// 한 변 100 cm이고 정점이 촘촘한 판이다. frontSign은 앞면의 부호다(MakeSplineMeshSceneMesh와 같다).
// 실패: 할당하지 못함.
bool MakeVirtualShadowScenePlate(double frontSign, SplineMeshSceneGeometry& out) noexcept;

// 지형 부분의 바닥(평평한 heightmap)과, 물체 하나의 자리에 뜬 산마루다. 변환과 경계를 바꾼다.
void PlaceVirtualShadowSceneGround(rocks::render::TerrainRenderDesc& desc) noexcept;
void PlaceVirtualShadowSceneRidge(rocks::render::TerrainRenderDesc& desc) noexcept;
// 산마루가 차지하는 물체 자리인가다. 지형 부분은 여기에 상자를 두지 않는다.
bool IsVirtualShadowSceneRidge(rocks::uint32 index) noexcept;

rocks::render::RenderHeightFogDesc VirtualShadowSceneFog() noexcept;
rocks::render::RenderHeterogeneousVolumeDesc
VirtualShadowSceneVolume(rocks::render::RenderMaterialId material) noexcept;
rocks::render::RenderVolumetricCloudDesc
VirtualShadowSceneCloud(VirtualShadowScenePart part,
                        rocks::render::RenderMaterialId material) noexcept;
rocks::render::VolumetricCloudSettings VirtualShadowSceneCloudSettings() noexcept;
rocks::render::RenderSkyAtmosphereDesc
VirtualShadowSceneAtmosphere(VirtualShadowScenePart part) noexcept;
rocks::render::RenderSkyLightDesc VirtualShadowSceneSkyLight() noexcept;

rocks::render::RenderLightDesc VirtualShadowSceneLight(VirtualShadowScenePart part,
                                                       rocks::uint32 light,
                                                       VirtualShadowSceneShadow shadow) noexcept;
// image는 그림의 번호다. 그림마다 다른 화면이라 앞 그림의 이력을 받지 않는다. framesLeft는 그림의
// 마지막 프레임까지 남은 수다. 지난 표를 읽는 부분은 카메라가 프레임마다 옆으로 옮겨 마지막에
// 제자리에 온다. 옮긴 만큼을 빠뜨리고 지난 표를 읽으면 그늘의 경계가 어긋난다.
rocks::render::ViewDesc MakeVirtualShadowSceneView(VirtualShadowScenePart part, rocks::uint32 image,
                                                   rocks::uint32 framesLeft) noexcept;
rocks::render::RendererSystemSettings
VirtualShadowSceneSettings(VirtualShadowSceneShadow shadow) noexcept;

// 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)들이다.
struct VirtualShadowSceneImages {
    explicit VirtualShadowSceneImages(rocks::Allocator& allocator) noexcept
        : unlit(allocator),
          images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)} {
    }

    rocks::Array<rocks::uint8>& Of(VirtualShadowSceneShadow shadow) noexcept {
        return images[static_cast<rocks::usize>(shadow)];
    }

    // 광원이 없는 그림이다. 부분마다 하나다.
    rocks::Array<rocks::uint8> unlit;
    // 광원 하나의 세 그림이다.
    rocks::Array<rocks::uint8> images[VirtualShadowSceneShadows];
};

using VirtualShadowSceneCheck = void (*)(bool, const char*) noexcept;

// 광원 하나의 그림들을 견준다. 실패: 할당하지 못하면 실패로 알린다.
void CheckVirtualShadowScene(VirtualShadowScenePart part, rocks::uint32 light,
                             const VirtualShadowSceneImages& images, rocks::Allocator& allocator,
                             VirtualShadowSceneCheck check) noexcept;

// 시각화(Docs/Design/VirtualShadows 13.6절)를 켠 표시 화면들이다. 화소는 RGBA8이다.
struct VirtualShadowSceneVisualizations {
    explicit VirtualShadowSceneVisualizations(rocks::Allocator& allocator) noexcept
        : paged(allocator), atlas(allocator), atlasPlain(allocator) {
    }

    // 가상 그림자를 읽는 화면이다.
    rocks::Array<rocks::uint8> paged;
    // 그림자 atlas를 읽는 화면을 시각화를 켜고 그린 것과 끄고 그린 것이다.
    rocks::Array<rocks::uint8> atlas;
    rocks::Array<rocks::uint8> atlasPlain;
};

// 가상 그림자를 읽는 화면만 시각화가 덮었는지 본다. 색 하나하나는
// RunVirtualShadowVisualizeRounds가 본다.
void CheckVirtualShadowSceneVisualization(const VirtualShadowSceneVisualizations& images,
                                          VirtualShadowSceneCheck check) noexcept;

} // namespace sandbox
