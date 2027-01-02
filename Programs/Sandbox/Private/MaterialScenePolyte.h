#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderSkinBone.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCards.h"
#include "PolyteTestShape.h"

// 장면 PY(Polyte 셰이딩 — Docs/Design/Polyte 6.2.3절과 6.1.2절)다. 같은 구 둘을 보통 메시와
// Polyte로 그려 GBuffer, 장면 색, velocity를 대조한다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는
// tangent를 UV에서 만들며 뒤집힌 변환이다. 그림자를 보는 그림에만 광원이 있다(5.8.2절). 편집
// 그림은 custom depth와 스텐실, hit proxy, 선택 코드도 대조한다(5.8.3절). 카드 그림은 두 구의
// Radia 카드를 찍은 atlas도 대조한다(5.8.4절). 묶음 그림은 물체마다 인스턴스 묶음으로 놓는다. 구운
// 그림은 정적 조명 표지와 간접 조도도 대조한다. 스킨 그림은 같은 구를 본 여덟로 굽힌다(8.9절).
// 변위 그림은 성긴 구의 위 반구를 밀고, CPU로 나눠 민 보통 메시와 대조한다(9.9절). 굽는 변위
// 그림은 같은 구를 쿠킹처럼 미리 밀어 보통 머티리얼로 그린다(9.8절). 조립 그림은 부품을 붙인 메시를
// 펼친 보통 메시와 대조한다(11.9절).
namespace sandbox {

inline constexpr rocks::render::RenderSceneId PolyteSceneId{76, 1, 0};
inline constexpr rocks::uint32 PolyteSceneObjects = 2;
// 그림자를 보는 그림은 그림자를 받을 벽(구를 누른 것)을 더 놓는다.
inline constexpr rocks::uint32 PolyteSceneMaxInstances = PolyteSceneObjects + 1;
// 벽은 왼쪽 구의 메시를 쓴다. 변위 그림의 벽은 제 메시가 있다: 벽의 머티리얼에는 변위가 없어
// Polyte는 밀지 않은 구를 그리므로, CPU로 민 보통 메시와는 견줄 수 없다. 잎 다발과 조립 메시의
// 벽도 매끈한 구를 쓴다.
inline constexpr rocks::uint32 PolyteSceneMeshCount = PolyteSceneObjects + 1;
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
    Cards,
    // Still의 두 구를 켜진 볼륨 라이트맵(장면 VL의 바탕)과 채널 0인 Stationary 태양 아래에 둔다.
    // 왼쪽 구만 볼륨에서 한 점 그림자를 읽는다(Docs/Design/Renderer 30.7.13절).
    Baked,
    // Baked의 장면에서 왼쪽 구가 라이트맵(홀수 UV 채널)을 갖고, 오른쪽 구는 볼륨을
    // 읽는다(Docs/Design/Renderer 30.8절).
    Lightmapped,
    // 볼륨이 없고 두 구가 서로 다른 라이트맵 atlas를 갖는다. 오른쪽 구는 짝수 UV 채널을 쓰고, 그
    // atlas에는 정적 그림자가 없다. 정적 그림자 대상은 라이트맵 때문에만 생긴다.
    LightmapOnly,
    // 반사광이 저마다 다른 머티리얼 넷(ClearCoat, 거친 금속, Cloth, TwoSidedFoliage)을 쓴 두 구를
    // 그림자가 있는 광원 셋과 하늘빛 아래에 두고 카메라 자리에서 반사 캡처를 찍는다. Polyte 그림의
    // 캡처는 Deferred와 Polyte로, 보통 메시 그림의 캡처는 Forward+와 대체 메시로 찍으므로, 두 길의
    // 표면 처리가 같은지까지 본다(Docs/Design/Renderer 30.3절).
    Captured
};

// cluster를 어느 래스터로 그리게 하는가다.
enum class PolyteSceneRaster : rocks::uint8 {
    Auto,
    Software,
    Hardware
};

// 두 구의 위 반구가 쓰는 WPO 머티리얼(M_PolyteOffsetOnly)과, 그 WPO가 거리로 꺼지는 구다.
enum class PolyteSceneOffsets : rocks::uint8 {
    // 그림마다의 머티리얼이다.
    None,
    Moving,
    // 왼쪽 구만 꺼진다.
    Mixed,
    // 왼쪽 구는 거리로, 오른쪽 구는 인스턴스의 설정으로 꺼진다.
    Stopped,
    // Stopped와 같이 끄지만 머티리얼(M_PolyteOffsetAlways)이 늘 민다. 왼쪽 구는 제자리에서는 거의
    // 화면 밖이고 밀려서 들어온다.
    Always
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
    Baked,
    // 구 대신 PolyteTestShape::MakeLeaves의 잎 다발이다. Polyte는 voxel로 줄인 것을 거칠게 골라
    // 그리고, 보통 메시는 잎마다 뒷면을 더한 원본이다. 머티리얼은 마스크도 WPO도 없는
    // 것뿐이다(voxel은 둘을 쓰지 않는다 — Docs/Design/Polyte 10.1절).
    Leaves,
    // 그 다발을 PolyteScenePose로 굽힌 스킨 메시다.
    SkinnedLeaves,
    // 줄인 구에 작은 구들을 붙인 조립 메시다(Docs/Design/Polyte 11장). 보통 메시는
    // PolyteTestAssembly::Expand로 펼친 것이다. 머티리얼은 Static과 같다.
    Assembly,
    // 그 조립 메시를 PolyteScenePose로 굽힌 스킨 메시다. 붙임도 본을 따라간다.
    SkinnedAssembly,
    // 성긴 구들의 조립 메시에 Displaced의 머티리얼을 쓴다. 보통 메시는 펼친 뒤에 민 것이다. 부품은
    // UV를 줄여 물결이 바탕의 것과 비슷한 길이다. 같은 픽셀 수로 나눈 물결이 비슷한 점을 갖는다.
    DisplacedAssembly,
    // 잎 다발에 작은 잎 다발들을 붙인 조립 메시다. Leaves처럼 voxel로 그린다.
    LeavesAssembly,
    // 카드 그림의 성긴 구다. 카드는 화면 설정과 상관없이 오차가 1 texel이 되는 단계를
    // 고른다(Docs/Design/Polyte 5.8.4절). 다음 단계의 오차(약 4.7 cm)가 texel(약 1.4 cm)보다 커서
    // 늘 원래 삼각형이므로 보통 메시와 texel마다 견줄 수 있다.
    Coarse,
    // 카드 그림의 조립 메시다. 부품은 cluster 하나라 더 거친 단계가 없고, 바탕과 붙임을 합치는 첫
    // 단계의 오차(약 7 cm)가 texel보다 크다.
    CoarseAssembly
};

constexpr bool PolyteSceneIsAssembly(PolyteSceneMeshKind meshes) noexcept {
    return meshes == PolyteSceneMeshKind::Assembly ||
           meshes == PolyteSceneMeshKind::SkinnedAssembly ||
           meshes == PolyteSceneMeshKind::DisplacedAssembly ||
           meshes == PolyteSceneMeshKind::LeavesAssembly ||
           meshes == PolyteSceneMeshKind::CoarseAssembly;
}

// 그릴 때 미는 메시인가다. Baked는 빌드할 때 민다.
constexpr bool PolyteSceneIsDisplaced(PolyteSceneMeshKind meshes) noexcept {
    return meshes == PolyteSceneMeshKind::Displaced ||
           meshes == PolyteSceneMeshKind::DisplacedAssembly;
}

constexpr bool PolyteSceneHasLeaves(PolyteSceneMeshKind meshes) noexcept {
    return meshes == PolyteSceneMeshKind::Leaves || meshes == PolyteSceneMeshKind::SkinnedLeaves ||
           meshes == PolyteSceneMeshKind::LeavesAssembly;
}

constexpr bool PolyteSceneIsSkinned(PolyteSceneMeshKind meshes) noexcept {
    return meshes == PolyteSceneMeshKind::Skinned || meshes == PolyteSceneMeshKind::SkinnedLeaves ||
           meshes == PolyteSceneMeshKind::SkinnedAssembly;
}

struct PolyteSceneRun {
    PolyteSceneCase scene = PolyteSceneCase::Still;
    bool layered = false;
    bool depthPrepass = true;
    const char* name = "";
    // 참이면 셰이더가 요청한 page만 올린다. 가려진 뒤쪽은 거친 채로 남는다.
    bool streamed = false;
    // 참이면 물체마다 인스턴스 묶음이다(두 그림 모두 — 5.1.1절). 자리 0이 물체이고, 자리 1은 끝
    // 거리 밖이라 Polyte의 거리 판정이 버려야 한다.
    bool groups = false;
    // 참이면 Editor 그림에서 섹션을 숨기고 외곽선에서 뺀다(PolyteSceneSectionStates).
    bool sectionStates = false;
    PolyteSceneRaster raster = PolyteSceneRaster::Auto;
    PolyteSceneMeshKind meshes = PolyteSceneMeshKind::Static;
    // 거짓이면 변위를 끈다(render.polyte.tessellation). CheckPolyteSceneDisplacement가 쓴다.
    bool tessellation = true;
    // 참이면 카메라가 프레임마다 옆과 위로 옮겨 간다.
    bool cameraMoves = false;
    // PolyteSceneRuns는 여기까지를 차례로 적는다. 새 필드는 이 아래에 더한다.
    // 참이면 변위 그림의 왼쪽 구에 밀기만 하는 머티리얼을 쓴다. CheckPolyteSceneFadedDisplacement가
    // 쓴다.
    bool displacesOnly = false;
    // 참이면 변위가 아주 가까이에서도 사라지고, 가장 안쪽이 바탕 표면이다.
    bool fadesDisplacement = false;
    // fadesDisplacement일 때 0이 아니면, 밀기만 하는 머티리얼의 변위가 이 view 깊이(cm)에서
    // 사라진다.
    float fadeDepth = 0.0f;
    PolyteSceneOffsets offsets = PolyteSceneOffsets::None;
    // 0이 아니면 대조하는 프레임에만 물체가 보이고, 작은 삼각형 목록의 상한이 이 값이다. 그 앞의
    // 프레임은 셀 것이 없어 CPU가 배율을 미리 낮추지 못한다.
    rocks::uint32 cutMicroTriangles = 0;
    // 참이면 나눈 작은 삼각형 가운데 보이지 않는 것을 센다(Polyte 9.4.3절).
    bool countsHiddenTriangles = false;
};

inline constexpr PolyteSceneRun PolyteSceneRuns[] = {
    {PolyteSceneCase::Still, false, true, "still, GBuffer storage"},
    {PolyteSceneCase::Still, true, true, "still, layered storage"},
    {PolyteSceneCase::Moving, false, true, "moving, GBuffer storage"},
    {PolyteSceneCase::Moving, false, false, "moving, GBuffer storage without a depth prepass"},
    {PolyteSceneCase::Moving, true, true, "moving, layered storage"},
    {PolyteSceneCase::Shadowed, false, true, "with shadows"},
    {PolyteSceneCase::Editor, false, true, "custom depth, picking and selection"},
    {PolyteSceneCase::Editor, false, true, "hidden and not outlined sections", false, false, true},
    {PolyteSceneCase::Cards, false, true, "Radia cards", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Coarse},
    {PolyteSceneCase::Still, false, true, "still, pages on request", true},
    {PolyteSceneCase::Still, false, true, "still, hardware raster", false, false, false,
     PolyteSceneRaster::Hardware},
    {PolyteSceneCase::Still, false, true, "skinned, software raster", false, false, false,
     PolyteSceneRaster::Software, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "skinned, hardware raster", false, false, false,
     PolyteSceneRaster::Hardware, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Moving, false, true, "skinned and moving, software raster", false, false,
     false, PolyteSceneRaster::Software, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Moving, true, true, "skinned and moving, hardware raster, layered storage",
     false, false, false, PolyteSceneRaster::Hardware, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Shadowed, false, true, "skinned with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Editor, false, true, "skinned, custom depth, picking and selection", false,
     false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "skinned, pages on request", true, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Skinned},
    {PolyteSceneCase::Still, false, true, "displaced", false, false, false, PolyteSceneRaster::Auto,
     PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Moving, false, true, "displaced and moving", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Moving, true, true, "displaced and moving, layered storage", false, false,
     false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Shadowed, false, true, "displaced with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Editor, false, true, "displaced, custom depth, picking and selection", false,
     false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Displaced},
    {PolyteSceneCase::Still, false, true, "baked displacement", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Baked},
    {PolyteSceneCase::Shadowed, false, true, "baked displacement with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Baked},
    {PolyteSceneCase::Moving, false, true, "moving, instance groups", false, true},
    {PolyteSceneCase::Shadowed, false, true, "with shadows, instance groups", false, true},
    {PolyteSceneCase::Editor, false, true, "custom depth, picking and selection, instance groups",
     false, true},
    {PolyteSceneCase::Cards, false, true, "Radia cards, instance groups", false, true, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Coarse},
    {PolyteSceneCase::Baked, false, true, "volume lightmap, GBuffer storage"},
    {PolyteSceneCase::Baked, true, true, "volume lightmap, layered storage"},
    {PolyteSceneCase::Baked, false, true, "volume lightmap, instance groups", false, true},
    {PolyteSceneCase::Lightmapped, false, true, "lightmap and volume lightmap, GBuffer storage"},
    {PolyteSceneCase::Lightmapped, true, true, "lightmap and volume lightmap, layered storage"},
    {PolyteSceneCase::LightmapOnly, false, true, "lightmaps only, GBuffer storage"},
    {PolyteSceneCase::LightmapOnly, true, true, "lightmaps only, layered storage"},
    {PolyteSceneCase::Captured, false, true, "reflection capture, GBuffer storage"},
    {PolyteSceneCase::Captured, true, true, "reflection capture, layered storage"},
    {PolyteSceneCase::Still, false, true, "leaves", false, false, false, PolyteSceneRaster::Auto,
     PolyteSceneMeshKind::Leaves},
    {PolyteSceneCase::Still, true, true, "leaves, layered storage", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves},
    {PolyteSceneCase::Moving, false, true, "leaves moving with the camera", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves, true, true},
    {PolyteSceneCase::Moving, true, true, "leaves moving with the camera, layered storage", false,
     false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves, true, true},
    {PolyteSceneCase::Shadowed, false, true, "leaves with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves},
    {PolyteSceneCase::Editor, false, true, "leaves, custom depth, picking and selection", false,
     false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves},
    {PolyteSceneCase::Cards, false, true, "leaves, Radia cards", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Leaves},
    {PolyteSceneCase::Moving, false, true, "skinned leaves moving with the camera", false, false,
     false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedLeaves, true, true},
    {PolyteSceneCase::Shadowed, false, true, "skinned leaves with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedLeaves},
    {PolyteSceneCase::Still, false, true, "assembly, software raster", false, false, false,
     PolyteSceneRaster::Software, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Still, true, true, "assembly, hardware raster, layered storage", false, false,
     false, PolyteSceneRaster::Hardware, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Still, false, true, "assembly, pages on request", true, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Moving, false, true, "assembly moving", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Moving, false, true, "assembly moving, instance groups", false, true, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Shadowed, false, true, "assembly with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Editor, false, true, "assembly, custom depth, picking and selection", false,
     false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Cards, false, true, "assembly, Radia cards", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::CoarseAssembly},
    {PolyteSceneCase::Baked, false, true, "assembly, volume lightmap", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::Assembly},
    {PolyteSceneCase::Still, false, true, "skinned assembly", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedAssembly},
    {PolyteSceneCase::Moving, true, true, "skinned assembly moving, layered storage", false, false,
     false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedAssembly},
    {PolyteSceneCase::Shadowed, false, true, "skinned assembly with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedAssembly},
    {PolyteSceneCase::Editor, false, true, "skinned assembly, custom depth, picking and selection",
     false, false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::SkinnedAssembly},
    {PolyteSceneCase::Still, false, true, "displaced assembly", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::DisplacedAssembly},
    {PolyteSceneCase::Moving, false, true, "displaced assembly moving", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::DisplacedAssembly},
    {PolyteSceneCase::Shadowed, false, true, "displaced assembly with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::DisplacedAssembly},
    {PolyteSceneCase::Still, false, true, "leaves assembly", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::LeavesAssembly},
    {PolyteSceneCase::Moving, true, true, "leaves assembly moving with the camera, layered storage",
     false, false, false, PolyteSceneRaster::Auto, PolyteSceneMeshKind::LeavesAssembly, true, true},
    {PolyteSceneCase::Shadowed, false, true, "leaves assembly with shadows", false, false, false,
     PolyteSceneRaster::Auto, PolyteSceneMeshKind::LeavesAssembly}};

// 캡처 그림의 cube 한 변(texel)이다.
inline constexpr rocks::uint32 PolyteSceneCaptureSize = 256;

// 묶음 그림에서 묶음 하나의 자리 수다.
inline constexpr rocks::uint32 PolyteSceneGroupSlots = 2;

// 라이트맵을 가진 구마다 atlas가 하나다. 계수 텍스처는 함께 쓰고 정적 그림자는 atlas 0에만 있다.
inline constexpr rocks::uint32 PolyteSceneAtlasSize = 1024;
inline constexpr rocks::uint32 PolyteSceneAtlasMips = 6;

enum class PolyteSceneAtlasTexture : rocks::uint8 {
    // 왼쪽 구의 계수, 오른쪽 구의 계수(색이 다르다), 왼쪽 구의 정적 그림자다.
    Coefficients,
    OtherCoefficients,
    StaticShadow,
    Count
};

inline constexpr rocks::uint32 PolyteSceneAtlasTextureCount =
    static_cast<rocks::uint32>(PolyteSceneAtlasTexture::Count);

constexpr rocks::uint32 PolyteSceneInstanceCount(PolyteSceneCase scene) noexcept {
    return scene == PolyteSceneCase::Shadowed ? PolyteSceneMaxInstances : PolyteSceneObjects;
}

// 그림자를 드리우는 광원 셋이 있는 그림이다.
constexpr bool PolyteSceneIsLit(PolyteSceneCase scene) noexcept {
    return scene == PolyteSceneCase::Shadowed || scene == PolyteSceneCase::Captured;
}

constexpr bool PolyteSceneHasVolume(PolyteSceneCase scene) noexcept {
    return scene == PolyteSceneCase::Baked || scene == PolyteSceneCase::Lightmapped;
}

constexpr bool PolyteSceneHasLightmap(PolyteSceneCase scene, rocks::uint32 object) noexcept {
    return scene == PolyteSceneCase::LightmapOnly ||
           (scene == PolyteSceneCase::Lightmapped && object == 0);
}

// 구운 조명과 Stationary 태양이 있는 그림이다.
constexpr bool PolyteSceneIsBaked(PolyteSceneCase scene) noexcept {
    return PolyteSceneHasVolume(scene) || PolyteSceneHasLightmap(scene, 0);
}

// view에 쓰인 셰이딩 bin의 수다. 머티리얼과 라이트맵 atlas의 쌍마다 하나이고, 숨긴 섹션 하나의
// 머티리얼은 그리지 않는다.
constexpr rocks::uint32 PolyteSceneBinCount(const PolyteSceneRun& run) noexcept {
    // 잎 다발은 서 있는 그림에서만 머티리얼이 둘이다.
    if (PolyteSceneHasLeaves(run.meshes)) {
        return run.scene == PolyteSceneCase::Still ? 2 : 1;
    }

    // WPO 그림은 두 구의 위 반구가 머티리얼 하나를 쓴다.
    if (run.offsets != PolyteSceneOffsets::None) {
        return run.scene == PolyteSceneCase::Still ? 2 : 3;
    }

    // 두 구가 머티리얼을 나눠 쓰는 그림이다. 변위 머티리얼만 구마다 다르다.
    const bool shares = run.scene == PolyteSceneCase::Still || run.scene == PolyteSceneCase::Baked;
    const rocks::uint32 count = !shares ? 4 : PolyteSceneIsDisplaced(run.meshes) ? 3 : 2;
    return run.sectionStates ? count - 1 : count;
}

// atlas의 텍스처(RGBA8, mip을 큰 것부터 이은 것)를 만든다. 값은 부드럽게 변하고, 계수의 밝기는
// mip마다 달라 다른 mip을 읽으면 드러난다. 할당하지 못하면 거짓이다.
bool FillPolyteSceneAtlas(rocks::Array<rocks::uint8>& bytes,
                          PolyteSceneAtlasTexture texture) noexcept;
// 구 object의 라이트맵 값이다. atlas id는 부르는 쪽이 넣는다.
rocks::render::RenderStaticLightingDesc PolyteSceneLighting(rocks::uint32 object) noexcept;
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
// 벽이 제 메시(PolyteSceneMeshCount의 마지막)를 쓰는 메시 종류인가다.
constexpr bool PolyteSceneWallHasMesh(PolyteSceneMeshKind meshes) noexcept {
    return PolyteSceneIsDisplaced(meshes) || PolyteSceneHasLeaves(meshes) ||
           PolyteSceneIsAssembly(meshes);
}

// run에 놓는 메시의 수다. 벽의 메시는 벽이 있는 그림에만 놓는다(page는 그리는 메시만 올라온다).
constexpr rocks::uint32 PolyteSceneMeshesOf(const PolyteSceneRun& run) noexcept {
    return PolyteSceneWallHasMesh(run.meshes) &&
                   PolyteSceneInstanceCount(run.scene) > PolyteSceneObjects
               ? PolyteSceneMeshCount
               : PolyteSceneObjects;
}

// phase는 PolyteScenePhases보다 작다.
rocks::Mat4d PolyteSceneTransform(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
// 스킨 그림에서 구의 pose다. 위쪽 절반을 굽히고 들어 올리며, Moving에서는 굽힌 각이 phase마다
// 다르다. 그림자를 받는 벽은 bind pose다.
struct PolyteScenePose {
    rocks::render::RenderSkinBone bones[PolyteTestShape::BoneCount];
};

PolyteScenePose PolyteScenePoseOf(PolyteSceneCase scene, rocks::uint32 object,
                                  rocks::uint32 phase) noexcept;
// 스킨 그림에서 pose가 구를 벗어나게 하는 최대 거리(cm)다. 메시의 bounds가 이만큼 크다.
inline constexpr double PolyteScenePoseReach = 30.0;
// 묶음 그림에서 object의 묶음을 놓는 변환이다. 자리 0을 이 변환에 놓으면 PolyteSceneTransform이다.
rocks::Mat4d PolyteSceneGroupTransform(PolyteSceneCase scene, rocks::uint32 object,
                                       rocks::uint32 phase) noexcept;

// 묶음 그림의 묶음마다의 자리와 값이다. updates가 이 객체의 칸을 가리킨다.
struct PolyteSceneGroups {
    explicit PolyteSceneGroups(PolyteSceneCase scene) noexcept;
    PolyteSceneGroups(const PolyteSceneGroups&) = delete;
    PolyteSceneGroups& operator=(const PolyteSceneGroups&) = delete;

    rocks::uint32 slots[PolyteSceneGroupSlots] = {};
    rocks::uint8 flags[PolyteSceneGroupSlots] = {};
    rocks::uint32 generations[PolyteSceneGroupSlots] = {};
    float randoms[PolyteSceneGroupSlots] = {};
    rocks::render::RenderInstanceMatrix locals[PolyteSceneMaxInstances][PolyteSceneGroupSlots];
    // 번호는 물체의 번호다.
    rocks::render::RenderInstanceGroupUpdate updates[PolyteSceneMaxInstances];
};

// showsObjects가 거짓이면 물체가 모두 카메라 뒤에 있다.
rocks::render::ViewDesc MakePolyteSceneView(const PolyteSceneRun& run, rocks::uint32 phase,
                                            bool showsObjects = true) noexcept;
// polyte가 거짓이면 보통 메시로 그린다. 참이면 원래 삼각형을 그대로 고르고, 잎 다발은 voxel을
// 고른다.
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
          hitProxy(allocator), hitProxySection(allocator), selection(allocator), cards(allocator),
          captureFaces(allocator) {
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
    // 캡처 그림에만 있다: 여섯 면의 색과 하늘 알파(RGBA16F)다.
    rocks::Array<rocks::uint8> captureFaces;
    // 보이는 voxel cluster의 수다.
    rocks::uint32 voxelClusters = 0;
    // 변위 표면을 나눈 patch의 수다(Polyte 9.4절).
    rocks::uint32 patches = 0;
    // 그 patch들의 작은 삼각형 수다.
    rocks::uint32 microTriangles = 0;
    // countsHiddenTriangles일 때 본 작은 삼각형, 그 가운데 가려진 것과 픽셀을 덮지 않는 것이다.
    rocks::uint32 dicedTriangles = 0;
    rocks::uint32 hiddenMicroTriangles = 0;
    rocks::uint32 emptyMicroTriangles = 0;
    // countsHiddenTriangles일 때 나눈 크기마다의 patch 수를 모두 더한 것과, 그 patch들의 작은
    // 삼각형이 될 수 있는 가장 작은 수와 가장 큰 수다.
    rocks::uint32 sizedPatches = 0;
    rocks::uint64 fewestTriangles = 0;
    rocks::uint64 mostTriangles = 0;
    // 머티리얼이 깊이를 그리는 (cluster, bin) 쌍의 수다.
    rocks::uint32 materialClusters = 0;
    // 소프트웨어 래스터가 그린 cluster의 수다.
    rocks::uint32 softwareClusters = 0;
    // 그림자 atlas의 목록 하나가 나눈 patch의 수 가운데 가장 큰 것이다.
    rocks::uint32 shadowPatches = 0;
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
// 잎 다발의 voxel과 원본을 대조한다. voxel 하나가 잎 여럿의 평균이라 픽셀마다 같지는 않다. 물체마다
// 덮은 넓이와 값의 평균을 견준다(광원이 있으면 화면 절반마다의 밝기다).
void CheckPolyteSceneLeaves(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                            const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 구운 그림의 정적 조명 표지(GBuffer B 알파)와 간접 조도(C 알파)를 대조한다.
void CheckPolyteSceneBaked(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                           const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 캡처 그림의 여섯 면에서 물체가 덮은 자리와 색을 대조한다.
void CheckPolyteSceneCapture(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                             const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 그림자가 화면에서 뚜렷한지 본다. 그렇지 않으면 위의 대조가 그림자를 보지 않는다.
void CheckPolyteSceneShadows(const PolyteSceneImages& shadowed, const PolyteSceneImages& unshadowed,
                             PolyteSceneCheck check) noexcept;
// 변위를 끈 그림이 보통 메시와 뚜렷이 다른지 본다. 그렇지 않으면 위의 대조가 변위를 보지 않는다.
// 변위가 모두 사라진 그림(faded)이 변위를 끈 그림(flat)과 같고, 둘 다 밀기만 하는 왼쪽 구를
// 나누지 않았는지 본다(Docs/Design/Polyte 9.4.2절). displaced는 변위를 켠 같은 장면이다.
void CheckPolyteSceneFadedDisplacement(const PolyteSceneImages& faded,
                                       const PolyteSceneImages& flat,
                                       const PolyteSceneImages& displaced,
                                       const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// run.offsets에 맞는 구 object의 WPO를 끄는 거리(cm)다. 0이면 끄지 않는다.
double PolyteSceneOffsetDistance(PolyteSceneOffsets offsets, rocks::uint32 object) noexcept;
// 구 object의 WPO를 인스턴스의 설정으로 켜는가다(evaluateWorldPositionOffset).
bool PolyteSceneEvaluatesOffset(PolyteSceneOffsets offsets, rocks::uint32 object) noexcept;
// WPO가 꺼진 구만 고정 기능으로 그렸는지와, WPO가 그림을 바꿨는지를 본다(Polyte 5.7.4절).
void CheckPolyteSceneOffsets(const PolyteSceneImages& moving, const PolyteSceneImages& mixed,
                             const PolyteSceneImages& stopped, const PolyteSceneRun& run,
                             PolyteSceneCheck check) noexcept;
// 머티리얼의 변위 값을 run에 맞춘다(fadesDisplacement). 밀기만 하는 머티리얼이면 displacesOnly가
// 참이다.
void FadePolyteSceneDisplacement(const PolyteSceneRun& run, bool displacesOnly,
                                 rocks::render::RenderMaterialDisplacement& displacement) noexcept;
// 변위가 구의 가운데에서 사라지는 그림(partial)에서 나눈 cluster와 나누지 않은 cluster 사이가
// 벌어지지 않는지 본다. reference는 사라지지 않는 같은 그림이다.
void CheckPolyteSceneFadeBoundary(const PolyteSceneImages& partial,
                                  const PolyteSceneImages& reference, const PolyteSceneRun& run,
                                  PolyteSceneCheck check) noexcept;
// 카메라가 한 번에 옮겨 와 목록이 넘친 프레임(cut)에 빠진 표면이 없는지 본다(Polyte 9.4.1절).
// reference는 목록이 넉넉한 같은 그림이다.
void CheckPolyteSceneRefit(const PolyteSceneImages& cut, const PolyteSceneImages& reference,
                           const PolyteSceneRun& run, PolyteSceneCheck check) noexcept;
// 가장 큰 factor가 1, 2, 3–4, 5–8인 patch의 수를 images에 모은다.
void CountPolyteScenePatchSizes(const rocks::uint32 (&sizes)[4],
                                PolyteSceneImages& images) noexcept;
// 보이지 않는 삼각형을 센 그림(counted)이 세지 않은 그림(reference)과 같고 센 수가 맞는지
// 본다(Polyte 9.4.3절).
void CheckPolyteSceneDicingStatistics(const PolyteSceneImages& counted,
                                      const PolyteSceneImages& reference,
                                      PolyteSceneCheck check) noexcept;
void CheckPolyteSceneDisplacement(const PolyteSceneImages& flat, const PolyteSceneImages& meshes,
                                  PolyteSceneCheck check) noexcept;

} // namespace sandbox
