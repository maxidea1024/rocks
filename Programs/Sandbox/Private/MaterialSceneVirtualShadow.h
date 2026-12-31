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

// 장면 VS(가상 그림자 — Docs/Design/VirtualShadows 8.9절)다. 같은 장면을 그림자 atlas와 가상
// 그림자로 그려 견준다. 해상도와 거르기가 달라 화소가 같을 수는 없으므로 그림자의 안쪽과 바깥쪽을
// 본다.
//
// 화소마다 몫 = (그림 − 광원 없는 그림) ÷ (그림자 없는 그림 − 광원 없는 그림)을 구한다. 빛 가운데
// 막히지 않고 온 비율이라 표면이든 안개든 같은 식이다.
//
// 부분마다 그림자를 읽는 셰이더가 다르다. 부분마다 렌더러를 새로 열고, 광원 넷을 차례로 하나씩
// 켠다.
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
    Count
};

inline constexpr rocks::uint32 VirtualShadowSceneParts =
    static_cast<rocks::uint32>(VirtualShadowScenePart::Count);

const char* VirtualShadowScenePartName(VirtualShadowScenePart part) noexcept;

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

rocks::render::RenderLightDesc VirtualShadowSceneLight(VirtualShadowScenePart part,
                                                       rocks::uint32 light,
                                                       VirtualShadowSceneShadow shadow) noexcept;
// image는 그림의 번호다. 그림마다 다른 화면이라 앞 그림의 이력을 받지 않는다.
rocks::render::ViewDesc MakeVirtualShadowSceneView(rocks::uint32 image) noexcept;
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

} // namespace sandbox
