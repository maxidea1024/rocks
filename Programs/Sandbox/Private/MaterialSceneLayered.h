#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 LS(다층 표면 저장 — Docs/Design/LayeredSurface 8.1절 LS2g4)다. 원점 카메라가 +X를 본다. 위쪽
// 상자들은 셰이딩 모델마다 하나이고, 아래쪽 벽은 프레임마다 머티리얼을 바꾼다. 벽에는 decal 셋이
// 걸린다. 같은 장면을 GBuffer 저장과 다층 저장으로 그려 대조한다.
// - 셰이딩 모델 상자와 slab 하나인 벽은 두 저장의 장면 색이 같다.
// - 가로로 섞은 벽의 장면 색은 slab 둘을 따로 그린 색의 무게 합이다. decal도 closure마다 같게
//   적용되므로 decal 자리에서도 그렇다.
// - 일부만 덮은 불투명 겉층은 아래층을 시선 쪽과 광원 쪽에서 한 번씩 가린다. 하늘빛과 발광은 시선
//   쪽만 가리므로, 아래층에서 광원 둘을 뺀 색을 따로 그려 나눈다.
//
// Baked는 같은 장면의 모든 물체에 라이트맵(장면 LM의 고품질 atlas — MaterialSceneLightmap.h)을 주고
// 광원 둘을 Stationary로 바꾼다(Renderer 30.7.6절 RS7e5c). 태양의 정적 그림자는 중간 값이고 point는
// 완전히 가려졌다. 하늘 확산은 라이트맵 표본이 더하고 하늘 반사는 구운 간접 조도와 섞인다. 위의
// 관계가 구운 확산과 정적 그림자를 넣어도 그대로 성립하고, GBuffer C 알파의 간접 조도도 두 저장이
// 같아야 한다.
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
    // 구운 장면에서도 라이트맵이 없는 Cloth다. 라이트맵 물체와 같은 view에서 정적 조명 정책 없이
    // 저장 이미지에 쓴다.
    ClothUnbaked,
    Count
};

// 벽의 머티리얼이다. A와 B는 slab 하나씩이고, Mix는 A와 B를 가로로 섞은 것, Coat는 A를 일부 덮은
// B다. SlabAPoint는 구운 장면에서 point의 정적 그림자 채널을 덜 가려진 것으로 바꾼 A다. SlabASky는
// 광원을 모두 뺀 A다. 둘 다 광원을 되돌리지 않으므로 마지막이다.
// TiltA와 TiltB는 법선이 반대로 기운 slab이고 TiltMix는 둘을 반씩 섞은 것이다. Profile과 ProfileB는
// subsurface profile이 있는 slab이고 ProfileMix는 둘을 섞은 것이다.
enum class LayeredSceneWall : rocks::uint8 {
    DefaultLit,
    SlabA,
    SlabB,
    Mix,
    Coat,
    TiltA,
    TiltB,
    TiltMix,
    Profile,
    ProfileB,
    ProfileMix,
    SlabAPoint,
    SlabASky,
    Count
};

enum class LayeredSceneDecal : rocks::uint8 {
    BaseColor,
    NormalRoughness,
    Emissive,
    Count
};

enum class LayeredSceneLighting : rocks::uint8 {
    Dynamic,
    Baked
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
inline constexpr rocks::uint32 LayeredScenePointLight = 1;

rocks::render::ViewDesc MakeLayeredSceneView() noexcept;
// directional과 point다. Dynamic이면 그림자가 없고, Baked면 정적 그림자 채널을 받은 Stationary다.
rocks::render::RenderLightDesc LayeredSceneLight(rocks::uint32 index,
                                                 LayeredSceneLighting lighting) noexcept;
// SlabAPoint 프레임의 point다. Baked면 태양과 같은 채널을 읽어 일부만 가려진다.
rocks::render::RenderLightDesc LayeredSceneVisiblePoint(LayeredSceneLighting lighting) noexcept;
// cube mesh(한 변 100 cm)의 local → world다.
rocks::Mat4d LayeredSceneBoxTransform(LayeredSceneBox box) noexcept;
rocks::Mat4d LayeredSceneWallTransform() noexcept;
rocks::Mat4d LayeredSceneDecalTransform(LayeredSceneDecal decal) noexcept;

using LayeredSceneCheck = void (*)(bool, const char*) noexcept;

// 저장 방식 하나로 그린 결과다. 두 배열은 LayeredSceneWall 순서고 크기는 LayeredSceneSize다.
struct LayeredSceneImages {
    explicit LayeredSceneImages(rocks::Allocator& allocator) noexcept
        : sceneColor(allocator), gbufferC(allocator) {
    }

    // 장면 색(RGBA16F)이다.
    rocks::Array<rocks::Array<rocks::uint8>> sceneColor;
    // GBuffer C(RGBA8)다. 알파에 구운 간접 조도가 있다.
    rocks::Array<rocks::Array<rocks::uint8>> gbufferC;
    float preExposure = 1.0f;
    // 광원이 정적 그림자 채널을 읽었는가다(RenderViewResult::readsStaticShadows).
    bool readsStaticShadows = false;
};

void CheckLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                       LayeredSceneLighting lighting, LayeredSceneCheck check) noexcept;

} // namespace sandbox
