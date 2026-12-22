#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 LS(다층 표면 저장 — Docs/Design/LayeredSurface 8.1절 LS2g4)다. 원점 카메라가 +X를 본다. 위쪽
// 상자들은 셰이딩 모델마다 하나이고, 아래쪽 벽은 프레임마다 머티리얼을 바꾼다. 벽에는 decal 셋이
// 걸린다. 같은 장면을 GBuffer 저장과 다층 저장으로 그려 대조한다.
// - 셰이딩 모델 상자와 slab 하나인 벽은 두 저장의 장면 색이 같다.
// - 층이 있는 벽(가로로 섞은 것, 일부만 덮은 겉층)의 장면 색은 slab 둘을 따로 그린 색의 무게
// 합이다.
//   decal도 closure마다 같게 적용되므로 decal 자리에서도 그렇다.
namespace sandbox {

inline constexpr rocks::IntVec2 LayeredSceneSize(256, 256);

// 시험 셰이딩 모델 상자다.
enum class LayeredSceneBox : rocks::uint8 {
    DefaultLit,
    Unlit,
    Subsurface,
    ClearCoat,
    Cloth,
    TwoSidedFoliage,
    Eye,
    Hair,
    SubsurfaceProfile,
    Count
};

// 벽의 머티리얼이다. A와 B는 slab 하나씩이고, Mix는 A와 B를 가로로 섞은 것, Coat는 A를 일부 덮은
// B다.
enum class LayeredSceneWall : rocks::uint8 {
    DefaultLit,
    SlabA,
    SlabB,
    Mix,
    Coat,
    Count
};

enum class LayeredSceneDecal : rocks::uint8 {
    BaseColor,
    NormalRoughness,
    Emissive,
    Count
};

inline constexpr rocks::uint32 LayeredSceneBoxCount =
    static_cast<rocks::uint32>(LayeredSceneBox::Count);
inline constexpr rocks::uint32 LayeredSceneWallCount =
    static_cast<rocks::uint32>(LayeredSceneWall::Count);
inline constexpr rocks::uint32 LayeredSceneDecalCount =
    static_cast<rocks::uint32>(LayeredSceneDecal::Count);
// 하늘 capture가 끝난 뒤의 프레임만 비교한다. 이 수만큼 먼저 그린 뒤 벽 머티리얼마다 한 프레임이다.
inline constexpr rocks::uint32 LayeredSceneWarmFrames = 2;
inline constexpr rocks::uint32 LayeredSceneFrames = LayeredSceneWarmFrames + LayeredSceneWallCount;
inline constexpr rocks::uint32 LayeredSceneLightCount = 2;

rocks::render::ViewDesc MakeLayeredSceneView() noexcept;
// 그림자 없는 directional과 point다.
rocks::render::RenderLightDesc LayeredSceneLight(rocks::uint32 index) noexcept;
// cube mesh(한 변 100 cm)의 local → world다.
rocks::Mat4d LayeredSceneBoxTransform(LayeredSceneBox box) noexcept;
rocks::Mat4d LayeredSceneWallTransform() noexcept;
rocks::Mat4d LayeredSceneDecalTransform(LayeredSceneDecal decal) noexcept;

using LayeredSceneCheck = void (*)(bool, const char*) noexcept;

// 두 배열은 LayeredSceneWall 순서의 장면 색(RGBA16F, LayeredSceneSize)이다.
void CheckLayeredScene(const rocks::Array<rocks::uint8> (&gbuffer)[LayeredSceneWallCount],
                       const rocks::Array<rocks::uint8> (&layered)[LayeredSceneWallCount],
                       LayeredSceneCheck check) noexcept;

} // namespace sandbox
