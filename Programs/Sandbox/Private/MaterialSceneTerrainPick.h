#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderTerrainDesc.h>
#include <Renderer/RenderView.h>

// 장면 TP(지형 picking과 선택 외곽선 — Docs/Design/Renderer 45.2.13절 TNR1e)다. 카메라(x 100)가
// +X를 보고, 세워 놓은 굴곡 있는 지형 2×2 component가 x 500에서 화면을 거의 채운다. component 1은
// 마지막 LOD로 고정하고 나머지는 LOD 0이다. component 3은 칸마다 구멍이 하나 있는 마스크
// 머티리얼(M_Masked — 지형 UV 0은 칸 좌표라 텍스처가 칸마다 되풀이된다)이고 나머지는 엔진 기본
// 머티리얼이다. 뒤에는 화면을 다 덮는 벽(메시)이 있다.
//
// 프레임 셋이다: (1) 선택 없음 — 화면 깊이를 읽어 픽셀마다 무엇이 보이는지 구한다, (2) 네
// component가 한 외곽선 묶음(소유 Actor를 고른 경우)이고 picking 요청을 싣는다, (3) component마다
// 다른 묶음(직접 고른 경우). 선택은 terrainEditorFlagUpdates로만 바꾼다.
//
// 기준은 CPU로 다시 만든 지형이 아니라 화면 깊이다. hit proxy pass가 화면과 다른 LOD나 높이로
// 그리면 어긋난다(LOD를 고정한 component가 LOD 차이를 드러낸다).
namespace sandbox {

inline constexpr rocks::uint32 TerrainPickSceneSteps = 3;
inline constexpr rocks::uint32 TerrainPickScenePlainStep = 0;
inline constexpr rocks::uint32 TerrainPickSceneActorStep = 1;
inline constexpr rocks::uint32 TerrainPickSceneComponentStep = 2;

inline constexpr rocks::uint32 TerrainPickSceneComponents = 4;
// 마지막 LOD로 고정한 component다.
inline constexpr rocks::uint32 TerrainPickSceneCoarse = 1;
// 구멍이 있는 component다.
inline constexpr rocks::uint32 TerrainPickSceneMasked = 3;
// 픽셀에 보이는 것이 벽이라는 값이다(component 번호 다음).
inline constexpr rocks::uint8 TerrainPickSceneWall = TerrainPickSceneComponents;

// 요청 순서(번호 = 차례 + 1)다: component마다 점 하나, 구멍 점, 화면 전체와 component 0 안의
// 사각형.
inline constexpr rocks::uint32 TerrainPickSceneHoleProbe = TerrainPickSceneComponents;
inline constexpr rocks::uint32 TerrainPickSceneAllProbe = TerrainPickSceneComponents + 1;
inline constexpr rocks::uint32 TerrainPickSceneInsideProbe = TerrainPickSceneComponents + 2;
inline constexpr rocks::uint32 TerrainPickSceneProbeCount = TerrainPickSceneComponents + 3;
inline constexpr rocks::uint32 TerrainPickScenePointCount = TerrainPickSceneComponents + 1;
// component 0 안 사각형의 반 폭(픽셀)이다.
inline constexpr rocks::int32 TerrainPickSceneInsideHalf = 3;

// component의 렌더 id다. generation은 component마다 다르다(결과가 그대로 돌려줘야 한다).
rocks::render::RenderTerrainId TerrainPickSceneId(rocks::uint32 component) noexcept;

// 벽(반 크기 cubeHalf인 cube)의 배치다.
rocks::Mat4d TerrainPickSceneWallTransform(double cubeHalf) noexcept;

// component의 렌더 값이다. heightmap은 FillTerrainSceneHeightmap(번호 % 2, 번호 / 2)이고
// materials·lodToMaterial은 packet을 적용할 때까지 빌린다.
rocks::render::TerrainRenderDesc
TerrainPickSceneDesc(rocks::uint32 component, rocks::render::RenderHandle heightmap,
                     rocks::Span<const rocks::render::RenderMaterialId> materials,
                     rocks::Span<const rocks::uint8> lodToMaterial) noexcept;

// step의 편집 선택 표시(TerrainRenderDesc::editorFlags)다.
rocks::uint32 TerrainPickSceneFlags(rocks::uint32 step, rocks::uint32 component) noexcept;

// 결과 하나와 받았는가다.
struct TerrainPickSceneResults {
    explicit TerrainPickSceneResults(rocks::Allocator& allocator) noexcept
        : results{rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator),
                  rocks::render::EditorPickResult(allocator)} {
    }

    rocks::render::EditorPickResult results[TerrainPickSceneProbeCount];
    bool received[TerrainPickSceneProbeCount] = {};
};
static_assert(TerrainPickSceneProbeCount == 7,
              "TerrainPickSceneResults initializes one result per probe");

struct TerrainPickSceneReadback {
    explicit TerrainPickSceneReadback(rocks::Allocator& allocator) noexcept
        : visible(allocator), viewDepth(allocator),
          displays{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                   rocks::Array<rocks::uint8>(allocator)},
          picks(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::render::RenderView view;
    // 픽셀에 보이는 것(component 번호나 TerrainPickSceneWall)과 view 깊이(cm)다.
    rocks::Array<rocks::uint8> visible;
    rocks::Array<float> viewDepth;
    // 점 요청의 픽셀이다.
    rocks::IntVec2 points[TerrainPickScenePointCount];
    // 프레임마다 화면(RGBA8 sRGB)과 외곽선 pass 수다.
    rocks::Array<rocks::uint8> displays[TerrainPickSceneSteps];
    rocks::uint32 outlinePasses[TerrainPickSceneSteps] = {};
    TerrainPickSceneResults picks;
};

// 화면 깊이(픽셀마다 4 byte — depth24면 24 bit unorm, 아니면 float)로 out.visible·viewDepth를
// 채우고 점 요청의 픽셀을 고른다. out.size와 out.view가 먼저 있어야 한다. 실패: 크기가 다르거나,
// 점을 찾지 못하거나, 할당 실패면 거짓이다.
bool FindTerrainPickPoints(rocks::Span<const rocks::uint8> depth, bool depth24,
                           TerrainPickSceneReadback& out) noexcept;

using TerrainPickSceneCheck = void (*)(bool, const char*) noexcept;

// (a) 점 지도: 3×3 이웃이 같은 칸은 화면에 보이는 것의 id다(지형이면 component, 구멍이면 벽).
// 가운데 픽셀의 깊이는 화면 깊이다. (b) 화면 전체 사각형은 네 component와 벽을 한 번씩, component 0
// 안 사각형은 그것만 준다. (c) 한 묶음이면 지형 윤곽에서 먼 픽셀은 선택 없는 화면과 같고(component
// 경계 포함), 윤곽은 선택색이다. (d) component마다 다른 묶음이면 그 경계가 선택색이다.
void CheckTerrainPickScene(const TerrainPickSceneReadback& run,
                           TerrainPickSceneCheck check) noexcept;

} // namespace sandbox
