#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/PostCanvasText.h>

// 색 보정 가시화(UE show flag VisualizeColorGrading)의 배치와 글자다(Docs/Design/Renderer 51.8.7절
// PP5b). 화면 구석에 색 분포 그림 셋 — RGB parade(오른쪽 아래), vector scope(왼쪽 아래), histogram
// (오른쪽 위) — 을 겹친다. GPU pass는 PostVisualizeColorGradingGpu.h다.
namespace rocks::render {

struct RenderView;

// 그림마다 채널 값의 칸 수다. 셰이더 ColorScopeBins와 같다.
inline constexpr uint32 ColorScopeBinCount = 1024;
// parade 왼쪽 눈금 판의 폭("-0.00 " 여섯 글자의 1.2배)이다.
inline constexpr int32 ColorScopeLabelWidth = 58;
inline constexpr int32 ColorScopeParadeTickCount = 13;
// parade가 보이는 값의 범위다. 셰이더 ColorScopeParadeMinimum·Range와 같다.
inline constexpr float ColorScopeParadeMinimum = -0.1f;
inline constexpr float ColorScopeParadeMaximum = 1.1f;

// 그림 셋의 사각형(픽셀, 화면 왼쪽 위 원점)과 세는 버퍼의 크기다. 작은 화면에서 크기가 0인 그림은
// 그리지 않는다.
struct ColorScopeLayout {
    IntVec2 viewSize;
    IntVec2 paradeMin;
    IntVec2 paradeSize;
    // parade가 세는 열 수와 열 하나가 평균하는 픽셀 열 수다.
    int32 paradeColumns = 1;
    int32 paradeColumnPixels = 1;
    IntVec2 vectorMin;
    int32 vectorSize = 0;
    IntVec2 histogramMin;
    IntVec2 histogramSize;

    // 버퍼의 uint 수다: parade, vector scope, histogram, 채널마다 가장 큰 histogram 값 셋이다.
    constexpr uint64 BufferWords() const noexcept {
        return (static_cast<uint64>(paradeColumns) * 3 + ColorScopeBinCount + 3) *
                   ColorScopeBinCount +
               3;
    }
};

// 색 보정 가시화를 그리는 view인가다.
ROCKS_RENDERER_API bool ColorGradingVisualized(const RenderView& view) noexcept;

// viewSize는 양수다.
//   MakeColorScopeLayout({1920, 1080}).paradeSize == IntVec2(540, 303)
ROCKS_RENDERER_API ColorScopeLayout MakeColorScopeLayout(IntVec2 viewSize) noexcept;

// parade 눈금 글자를 넣고 넣은 줄 수를 돌려준다.
ROCKS_RENDERER_API uint32 AddColorScopeLabels(PostCanvasText& canvas,
                                              const ColorScopeLayout& layout) noexcept;

} // namespace rocks::render
