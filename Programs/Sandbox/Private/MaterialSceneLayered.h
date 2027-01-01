#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderSpecularProfileDesc.h>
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
// Forward+ view(10.5절 LS3)도 같은 장면을 그린다. 벽의 무게 합이 같은 식을 따르고, slab 하나인 벽은
// GBuffer 저장과 같다. 다층 저장은 MFP 산란과 겉층의 거친 굴절(11.4절 LS4)도 본다: 법선 decal이
// 만든 밝기의 계단이 벽에서 얼마나 무뎌지는지를 켠 프레임과 끈 프레임으로 잰다. 이어서 Unlit 벽
// 앞에 반투명 판을 세워 배경에 한 일을 손 계산과 대조한다.
//
// 거친 확산(12.1절 LS5a)을 켠 벽은 어느 저장에서나 같은 비율로 바뀐다. 글린트 벽(12.2절 LS5b)은 B의
// 절반을 조각으로 덮은 것이라 평균이 B의 절반이고 화소마다 밝기가 다르다. GBuffer 저장은 고르게
// 절반이다. SpecularProfile 벽은 B에 각도와 무관한 색을 곱한 것이라 어느 저장에서나 B의 그
// 배다(12.3절 LS5c).
//
// Baked는 같은 장면의 모든 물체에 라이트맵(장면 LM의 고품질 atlas — MaterialSceneLightmap.h)을 주고
// 광원 둘을 Stationary로 바꾼다(Renderer 30.7.6절 RS7e5c). 태양의 정적 그림자는 중간 값이고 point는
// 완전히 가려졌다. 하늘 확산은 라이트맵 표본이 더하고 하늘 반사는 구운 간접 조도와 섞인다.
// 저장마다의 비교와 벽의 무게 합이 구운 확산과 정적 그림자를 넣어도 그대로 성립하고, GBuffer C
// 알파의 간접 조도도 두 저장이 같아야 한다.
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
// B다. CoatRough는 거친 굴절을 켠 Coat다(겉층이 얇아 흐려지지 않는다). Scatter는 MFP로 산란하는
// slab이고 ScatterOff는 산란을 끈 것이다. RoughOff와 Rough는 두꺼운 거친 겉층의 벽을 거친 굴절
// 없이, 있이 그린 것이다. RoughDiffuse는 거친 확산을 켠 A이고 Glint는 글린트를 더한 B,
// SpecularProfile은 specular profile을 더한 B다.
// TiltA와 TiltB는 법선이 반대로 기운 slab이고 TiltMix는 둘을 반씩 섞은 것이다. Profile과 ProfileB는
// subsurface profile이 있는 slab이고 ProfileMix는 둘을 섞은 것이다. SlabAPoint는 구운 장면에서
// point의 정적 그림자 채널을 덜 가려진 것으로 바꾼 A다. SlabASky는 광원을 모두 뺀 A다. 둘 다 광원을
// 되돌리지 않으므로 마지막이다.
enum class LayeredSceneWall : rocks::uint8 {
    DefaultLit,
    SlabA,
    SlabB,
    Mix,
    Coat,
    CoatRough,
    Scatter,
    ScatterOff,
    RoughOff,
    Rough,
    RoughDiffuse,
    Glint,
    SpecularProfile,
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

// 벽 앞에 세우는 반투명 판이다. 벽은 Unlit이고, Background는 판이 없는 프레임이다.
// - ColoredGlass: 확산도 정반사도 없는 부피다. 배경에 색 투과를 곱하기만 한다.
// - GreyGlass: 같은 부피를 절반만 덮고 회색 투과로 합성한다.
// - UnlitTransmittance: 발광을 더하고 배경에 투과 색을 곱한다.
// - HalfLit: SlabA를 절반만 덮는다. 벽 SlabA와 배경의 평균이다.
enum class LayeredScenePanel : rocks::uint8 {
    Background,
    ColoredGlass,
    GreyGlass,
    UnlitTransmittance,
    HalfLit,
    Count
};

// 장면을 그리는 방식이다.
enum class LayeredSceneRun : rocks::uint8 {
    GBuffer,
    Layered,
    ForwardPlus
};

enum class LayeredSceneDecal : rocks::uint8 {
    BaseColor,
    NormalRoughness,
    Emissive,
    Count
};

enum class LayeredSceneLighting : rocks::uint8 {
    Dynamic,
    // Dynamic에서 point 자리만 rect light다. 셰이딩 모델마다의 rect 반사가 두 저장에서 같은지만
    // 본다(셰이더 시스템 16.7절 SSD113).
    Rect,
    Baked
};

inline constexpr rocks::uint32 LayeredSceneBoxCount =
    static_cast<rocks::uint32>(LayeredSceneBox::Count);
inline constexpr rocks::uint32 LayeredSceneWallCount =
    static_cast<rocks::uint32>(LayeredSceneWall::Count);
inline constexpr rocks::uint32 LayeredScenePanelCount =
    static_cast<rocks::uint32>(LayeredScenePanel::Count);
inline constexpr rocks::uint32 LayeredSceneDecalCount =
    static_cast<rocks::uint32>(LayeredSceneDecal::Count);
// 하늘 capture가 끝난 뒤의 프레임만 비교한다. 이 수만큼 먼저 그린 뒤 벽 머티리얼과 판마다
// 한 프레임이다.
inline constexpr rocks::uint32 LayeredSceneWarmFrames = 2;
inline constexpr rocks::uint32 LayeredSceneFrames =
    LayeredSceneWarmFrames + LayeredSceneWallCount + LayeredScenePanelCount;
inline constexpr rocks::uint32 LayeredSceneLightCount = 2;
inline constexpr rocks::uint32 LayeredScenePointLight = 1;

// 읽는 프레임 하나가 그리는 것이다. 광원을 빼는 벽 SlabASky가 마지막이고 판은 그 앞이다.
struct LayeredSceneFrame {
    bool panel = false;
    // LayeredScenePanel 또는 LayeredSceneWall의 값이다.
    rocks::uint32 index = 0;
};

// 한 방식으로 그린 결과다. 크기는 LayeredSceneSize다.
struct LayeredSceneImages {
    explicit LayeredSceneImages(rocks::Allocator& allocator) noexcept;

    rocks::Array<rocks::uint8>& At(LayeredSceneFrame frame) noexcept {
        return frame.panel ? panels[frame.index] : walls[frame.index];
    }

    const rocks::Array<rocks::uint8>& At(LayeredSceneWall wall) const noexcept {
        return walls[static_cast<rocks::uint32>(wall)];
    }

    const rocks::Array<rocks::uint8>& At(LayeredScenePanel panel) const noexcept {
        return panels[static_cast<rocks::uint32>(panel)];
    }

    const rocks::Array<rocks::uint8>& GBufferCOf(LayeredSceneWall wall) const noexcept {
        return gbufferC[static_cast<rocks::uint32>(wall)];
    }

    // 읽는 프레임마다의 장면 색(RGBA16F)이다.
    rocks::Array<rocks::uint8> walls[LayeredSceneWallCount];
    rocks::Array<rocks::uint8> panels[LayeredScenePanelCount];
    // 벽마다의 GBuffer C(RGBA8)다. 알파에 구운 간접 조도가 있다. Forward+ 실행은 비운다.
    rocks::Array<rocks::uint8> gbufferC[LayeredSceneWallCount];
    float preExposure = 1.0f;
    // 광원이 정적 그림자 채널을 읽었는가다(RenderViewResult::readsStaticShadows).
    bool readsStaticShadows = false;
};

// read는 처음 읽는 프레임부터의 번호다.
LayeredSceneFrame LayeredSceneFrameAt(rocks::uint32 read) noexcept;
rocks::render::ViewDesc MakeLayeredSceneView(LayeredSceneRun run, LayeredSceneFrame frame) noexcept;
// 이 프레임이 겉층의 거친 굴절을 켜는가다.
bool LayeredSceneRoughRefraction(LayeredSceneFrame frame) noexcept;
// 이 프레임이 거친 확산을 켜는가다.
bool LayeredSceneRoughDiffuse(LayeredSceneFrame frame) noexcept;
// SpecularProfile 벽의 profile 곡선이다. 두 곡선 모두 각도와 무관한 색이다.
rocks::render::RenderSpecularProfileSample LayeredSceneSpecularProfile() noexcept;
// directional과 point(Rect면 rect light)다. Baked가 아니면 그림자가 없고, Baked면 정적 그림자
// 채널을 받은 Stationary다.
rocks::render::RenderLightDesc LayeredSceneLight(rocks::uint32 index,
                                                 LayeredSceneLighting lighting) noexcept;
// SlabAPoint 프레임의 point다. Baked면 태양과 같은 채널을 읽어 일부만 가려진다.
rocks::render::RenderLightDesc LayeredSceneVisiblePoint(LayeredSceneLighting lighting) noexcept;
// cube mesh(한 변 100 cm)의 local → world다.
rocks::Mat4d LayeredSceneBoxTransform(LayeredSceneBox box) noexcept;
rocks::Mat4d LayeredSceneWallTransform() noexcept;
// 벽 바로 앞에 세운 판이다. 벽 앞면을 모두 덮는다.
rocks::Mat4d LayeredScenePanelTransform() noexcept;
rocks::Mat4d LayeredSceneDecalTransform(LayeredSceneDecal decal) noexcept;

using LayeredSceneCheck = void (*)(bool, const char*) noexcept;

// Rect 실행이 정말 rect light로 비췄는가다: Unlit 말고는 모든 상자의 색이 Dynamic 실행과 다르다.
void CheckRectLayeredScene(const LayeredSceneImages& point, const LayeredSceneImages& rect,
                           LayeredSceneCheck check) noexcept;

void CheckLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& layered,
                       LayeredSceneLighting lighting, LayeredSceneCheck check) noexcept;

// Forward+ 실행을 대조한다. closures는 쿠킹한 셰이더가 불투명 closure 여럿을 담는가(LSD29)이고,
// dualSource는 형식이 색 투과 블렌드를 지원하는가다. 반투명 판은 Dynamic만 본다.
void CheckForwardLayeredScene(const LayeredSceneImages& gbuffer, const LayeredSceneImages& forward,
                              LayeredSceneLighting lighting, bool closures, bool dualSource,
                              LayeredSceneCheck check) noexcept;

} // namespace sandbox
