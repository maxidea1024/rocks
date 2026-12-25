#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostVisualizeLocalExposure.h>

// temporal super resolution 가시화(Docs/Design/Renderer 54.9절 TS5d — UE 5.8 r.TSR.Visualize·show
// flag VisualizeTSR)의 종류와 Overview 칸 배치다. 업스케일러가 칸을 그리고 후처리 사슬이 톤 매핑
// 뒤에 칸 이름을 쓴다.
//
// 사용 예(콘솔에서): render.tsr.visualization_mode 2 — 이력을 버린 자리만 화면 전체에 본다.
// 사용 예(코드에서):
//   ViewDesc desc;
//   desc.visualizeSuperResolution = true;   // Overview 열 칸
namespace rocks::render {

// 0 이상은 값 하나이고 셰이더의 SUPER_RESOLUTION_VIEW_*와 같다.
enum class SuperResolutionVisualization : int32 {
    // 재투영 field 일곱 칸이다.
    FieldOverview = -3,
    // show flag와 상관없이 Overview다.
    Overview = -2,
    // show flag가 켜진 view만 Overview다(기본).
    ShowFlag = -1,
    // 쌓인 표본의 양이다: 빨강 없음 → 녹색 다 참.
    SampleCount = 0,
    // 앞 프레임에 없던 자리다: 빨강 드러남, 주황 가렸던 물체의 벡터로 채움, 분홍 화면 밖.
    Disocclusion = 1,
    // 색이 달라 버린 만큼과 현재 색의 범위로 자른 만큼이다: 빨강 전부 → 흰색 없음.
    Rejection = 2,
    Clamp = 3,
    // 오래된 이력을 되살린 자리와 그 색이다.
    Resurrection = 4,
    ResurrectedColor = 5,
    // 공간 anti-aliasing이 옮긴 화소다(녹색).
    AntiAliasing = 6,
    // 깜박임으로 본 화소다: 녹색 → 노랑 → 빨강으로 크다.
    Flickering = 7,
    Field = 8,
    FieldOffset = 9,
    FieldCoverage = 10,
    FieldAntiAliasing = 11,
    FieldNullJacobian = 12,
    FieldClampedJacobian = 13,
    FieldDilatedJacobian = 14,
    ThinGeometry = 15
};

inline constexpr uint32 SuperResolutionOverviewTileCount =
    static_cast<uint32>(VisualizeBufferTilesPerSide * VisualizeBufferTilesPerSide);
// 빈 칸이다. 장면 색이 그대로 보인다.
inline constexpr int32 SuperResolutionEmptyTile = 255;

// 이 설정과 show flag의 view가 가시화하는가다(UE IsVisualizeTSREnabled).
ROCKS_RENDERER_API bool SuperResolutionVisualized(const PostSuperResolutionSettings& settings,
                                                  bool showFlag) noexcept;

// 가시화하는 view가 보일 것이다. ShowFlag는 Overview가 되고 범위 밖 값은 끝 값이 된다.
ROCKS_RENDERER_API SuperResolutionVisualization
ResolveSuperResolutionVisualization(const PostSuperResolutionSettings& settings) noexcept;

// 칸으로 나눠 보이는가다.
constexpr bool IsSuperResolutionOverview(SuperResolutionVisualization visualization) noexcept {
    return static_cast<int32>(visualization) < 0;
}

// Overview 칸(왼쪽 위부터 가로로)이 보일 값이다. 끈 기능의 칸은 비운다. overview가 값 하나면 모두
// 빈 칸이다.
ROCKS_RENDERER_API void
SuperResolutionOverviewTiles(SuperResolutionVisualization overview,
                             const PostSuperResolutionSettings& settings,
                             int32 (&tiles)[SuperResolutionOverviewTileCount]) noexcept;

// 칸 이름을 넣는다. 이름 뒤에 그 값만 볼 CVar를 붙인다. 넣은 줄 수를 돌려준다.
ROCKS_RENDERER_API uint32
AddSuperResolutionOverviewLabels(PostCanvasText& canvas, IntVec2 outputSize,
                                 const PostSuperResolutionSettings& settings) noexcept;

} // namespace rocks::render
