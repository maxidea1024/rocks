#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderSkinBone.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCards.h"
#include "PolyteTestShape.h"

// 장면 PY(Polyte 셰이딩 — Docs/Design/Polyte 6.2.3절과 6.1.2절)다. 같은 구 둘을 보통 메시와
// Polyte로 그려 GBuffer, 장면 색, velocity를 대조한다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는
// tangent를 UV에서 만들며 뒤집힌 변환이다. 그림자를 보는 그림에만 광원이 있다(5.8.2절). 편집
// 그림은 custom depth와 스텐실, hit proxy, 선택 코드도 대조한다(5.8.3절). 카드 그림은 두 구의
// Radia 카드를 찍은 atlas도 대조한다(5.8.4절). 스킨 그림은 같은 구를 본 여덟로 굽힌다(8.9절). 변위
// 그림은 성긴 구의 위 반구를 밀고, CPU로 나눠 민 보통 메시와 대조한다(9.9절). 굽는 변위
// 그림은 같은 구를 쿠킹처럼 미리 밀어 보통 머티리얼로 그린다(9.8절).
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteSceneId{76, 1, 0};
inline constexpr rocks::uint32 PolyteSceneObjects = 2;
// 그림자를 보는 그림은 그림자를 받을 벽(왼쪽 구를 누른 것)을 더 놓는다.
inline constexpr rocks::uint32 PolyteSceneMaxInstances = PolyteSceneObjects + 1;
inline constexpr rocks::uint32 PolyteSceneLights = 3;
inline constexpr rocks::IntVec2 PolyteSceneSize{512, 256};
// 움직임이 되풀이되는 프레임 수다. 다층 저장이 값을 흩는 잡음의 주기(프레임 번호의 8주기)와 같다.
inline constexpr rocks::uint32 PolyteScenePhases = 8;

enum class PolyteSceneCase : rocks::uint8 {
    // 서 있는 두 구다. 위 반구는 M_PolyteAttributes(UV 둘, 정점 색, 화면 미분, tangent 공간 법선),
    // 아래 반구는 엔진 기본 머티리얼이다. velocity는 아무도 쓰지 않는다.
    Still,
    // 왼쪽 구는 움직이고(마스크, motion vector offset과 temporal 반응성), 오른쪽 구는 서서
    // 머티리얼만 움직인다(WPO와 PDO, M_PolyteAttributes).
    Moving,
    // 서 있는 두 구가 방향광, spot, point의 그림자를 벽과 서로에게 드리운다. 왼쪽 구는 마스크와
    // 양면 그림자, 오른쪽 구는 WPO와 PDO다.
    Shadowed,
    // Shadowed의 머티리얼을 쓴 두 구가 서로 다른 스텐실로 custom depth를 쓰고, 왼쪽 구는 선택,
    // 오른쪽 구는 하위 선택이다. 광원은 없다.
    Editor,
    // Shadowed의 머티리얼을 쓴 두 구의 카드를 프레임마다 모두 찍는다. 카드에는 마스크로 버린
    // 자리가 남고 WPO가 없다. 광원은 없다.
    Cards
};

// cluster를 어느 래스터로 그리게 하는가다.
enum class PolyteSceneRaster : rocks::uint8 {
    Auto,
    Software,
    Hardware
};

// 두 구의 메시다.
enum class PolyteSceneMeshKind : rocks::uint8 {
    Static,
    // PolyteScenePose로 굽힌 스킨 메시다.
    Skinned,
    // 위 반구가 변위 머티리얼(왼쪽은 마스크와 식, 오른쪽은 WPO와 텍스처)인 성긴 구다. 보통 메시는
    // PolyteTestShape::MakeDisplaced가 CPU에서 민 것이다.
    Displaced,
    // Displaced와 같은 모양을 BakePolyteDisplacement로 빌드할 때 민 구다. 머티리얼은 Static과 같다.
    Baked
};

struct PolyteSceneRun {
    PolyteSceneCase scene = PolyteSceneCase::Still;
    bool layered = false;
    bool depthPrepass = true;
    const char* name = "";
    // 참이면 셰이더가 요청한 page만 올린다. 가려진 뒤쪽은 거친 채로 남는다.
    bool streamed = false;
    // 참이면 Editor 그림에서 섹션을 숨기고 외곽선에서 뺀다(PolyteSceneSectionStates).
    bool sectionStates = false;
    PolyteSceneRaster raster = PolyteSceneRaster::Auto;
    PolyteSceneMeshKind meshes = PolyteSceneMeshKind::Static;
    // 거짓이면 변위를 끈다(render.polyte.tessellation). CheckPolyteSceneDisplacement가 쓴다.
    bool tessellation = true;
};

inline constexpr PolyteSceneRun PolyteSceneRuns[] = {
    {PolyteSceneCase::Still, false, true, "still, GBuffer storage"},
    {PolyteSceneCase::Still, true, true, "still, layered storage"},
    {PolyteSceneCase::Moving, false, true, "moving, GBuffer storage"},
    {PolyteSceneCase::Moving, false, false, "moving, GBuffer storage without a depth prepass"},
    {PolyteSceneCase::Moving, true, true, "moving, layered storage"},
    {PolyteSceneCase::Shadowed, false, true, "with shadows"},
    {PolyteSceneCase::Editor, false, true, "custom depth, picking and selection"},
    {PolyteSceneCase::Editor, false, true, "hidden and not outlined sections", false, true},
    {PolyteSceneCase::Cards, false, true, "Radia cards"},
    {PolyteSceneCase::Still, false, true, "still, pages on request", true},
    {PolyteSceneCase::Still, false, true, "still, hardware raster", false, false,
     PolyteSceneRaster::Hardware},
    {PolyteSceneCase::Still, false, true, "skinned, software raster", false, false,
     PolyteSceneRaster::Software, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "skinned, hardware raster", false, false,
     PolyteSceneRaster::Hardware, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Moving, false, true, "skinned and moving, software raster", false, false,
     PolyteSceneRaster::Software, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Moving, true, true, "skinned and moving, hardware raster, layered storage",
     false, false, PolyteSceneRaster::Hardware, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Shadowed, false, true, "skinned with shadows", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Editor, false, true, "skinned, custom depth, picking and selection", false,
     false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "skinned, pages on request", true, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "displaced", false, false, PolyteSceneRaster::Auto,
     PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Moving, false, true, "displaced and moving", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Moving, true, true, "displaced and moving, layered storage", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Shadowed, false, true, "displaced with shadows", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Editor, false, true, "displaced, custom depth, picking and selection", false,
     false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Still, false, true, "baked displacement", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Baked},
    {PolyteSceneCase::Shadowed, false, true, "baked displacement with shadows", false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Baked}};

constexpr rocks::uint32 PolyteSceneInstanceCount(PolyteSceneCase scene) noexcept {
    return scene == PolyteSceneCase::Shadowed ? PolyteSceneMaxInstances : PolyteSceneObjects;
}

// 그림자를 보는 그림의 광원이다(방향광, spot, point).
rocks::render::RenderLightDesc PolyteSceneLight(rocks::uint32 index, bool shadows) noexcept;
// 편집 그림에서 구가 custom depth에 쓰는 스텐실이다. 오른쪽 구는 mask가 값의 한 bit만 남긴다.
rocks::render::RenderCustomDepthDesc PolyteSceneCustomDepth(PolyteSceneCase scene,
                                                            rocks::uint32 object) noexcept;
// 편집 그림에서 구의 선택 표시(RenderInstanceFlagBits)다.
rocks::uint32 PolyteSceneEditorFlags(PolyteSceneCase scene, rocks::uint32 object) noexcept;
// run.sectionStates인 그림에서 구의 섹션 상태(RenderSectionStateFlag)다. 다른 그림은 비어 있다.
rocks::Span<const rocks::uint8> PolyteSceneSectionStates(const PolyteSceneRun& run,
                                                         rocks::uint32 object) noexcept;
// phase는 PolyteScenePhases보다 작다.
rocks::Mat4d PolyteSceneTransform(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
// 스킨 그림에서 구의 pose다. 서 있는 그림의 왼쪽 구는 bind pose고, 다른 구는 위쪽 절반을 굽히고
// 들어 올린다. Moving에서는 굽힌 각이 phase마다 다르다. 그림자를 받는 벽은 bind pose다.
struct PolyteScenePose {
    rocks::render::RenderSkinBone bones[PolyteTestShape::BoneCount];
};

PolyteScenePose PolyteScenePoseOf(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
// 스킨 그림에서 pose가 구를 벗어나게 하는 최대 거리(cm)다. 메시의 bounds가 이만큼 크다.
inline constexpr double PolyteScenePoseReach = 30.0;
rocks::render::ViewDesc MakePolyteSceneView(PolyteSceneCase scene, rocks::uint32 phase) noexcept;
// polyte가 거짓이면 보통 메시로 그린다. 참이면 원래 삼각형을 그대로 고른다.
rocks::render::RendererSystemSettings PolyteSceneSettings(const PolyteSceneRun& run,
                                                          bool polyte) noexcept;
// 반지름 100 cm 구의 카드 여섯이다.
struct PolyteSceneCards : RadiaCardSceneCards {
    PolyteSceneCards() noexcept;
};

// 읽은 그림이다(줄 사이 빈 곳 없음). RGB10A2, RGBA8, RGBA8(sRGB), RGBA16Float, RGBA16Float다.
struct PolyteSceneImages {
    explicit PolyteSceneImages(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), sceneColor(allocator),
          velocity(allocator), customDepth(allocator), customStencil(allocator),
          hitProxy(allocator), hitProxySection(allocator), selection(allocator), cards(allocator) {
    }

    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> sceneColor;
    rocks::Array<rocks::uint8> velocity;
    // 편집 그림에만 있다: 장치 깊이, 스텐실, GPU Scene 행 + 1(RGBA8), 섹션 + 1(RGBA8), 선택
    // 코드(R8)다.
    rocks::Array<float> customDepth;
    rocks::Array<rocks::uint8> customStencil;
    rocks::Array<rocks::uint8> hitProxy;
    rocks::Array<rocks::uint8> hitProxySection;
    rocks::Array<rocks::uint8> selection;
    // 카드 그림에만 있다: 두 구의 카드, 페이지, texel 차례다(atlas의 자리와 상관없다).
    rocks::Array<RadiaCardTexelValue> cards;
};

using PolyteSceneCheck = void (*)(bool, const char*) noexcept;

void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 편집 그림의 custom depth, 스텐실, hit proxy의 물체와 섹션, 선택 코드를 대조한다.
void CheckPolyteSceneEditor(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                            const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 찍은 카드의 texel을 cards에 모은다. 찍지 않은 카드가 있거나 할당하지 못하면 거짓이다.
bool CollectPolyteSceneCards(const rocks::render::RadiaScene& radia,
                             const RadiaCardSceneReadback& read,
                             PolyteSceneImages& images) noexcept;
void CheckPolyteSceneCards(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                           PolyteSceneCheck check) noexcept;
// 그림자가 화면에서 뚜렷한지 본다. 그렇지 않으면 위의 대조가 그림자를 보지 않는다.
void CheckPolyteSceneShadows(const PolyteSceneImages& shadowed, const PolyteSceneImages& unshadowed,
                             PolyteSceneCheck check) noexcept;
// 변위를 끈 그림이 보통 메시와 뚜렷이 다른지 본다. 그렇지 않으면 위의 대조가 변위를 보지 않는다.
void CheckPolyteSceneDisplacement(const PolyteSceneImages& flat, const PolyteSceneImages& meshes,
                                  PolyteSceneCheck check) noexcept;

} // namespace sandbox
