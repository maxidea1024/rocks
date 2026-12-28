#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/ViewDesc.h>

namespace rocks::render {

class PostCanvasText;

// view 하나의 표면 저장이다.
struct LayeredVisualizeStorage {
    // 다층 저장이면 참, GBuffer 저장이면 거짓이다.
    bool layered = false;
    // 화소당 할당한 byte다.
    uint32 bytesPerPixel = 0;
    // 화소 하나가 가질 수 있는 closure 수다(1–LayeredMaxClosures).
    uint32 closures = 1;
    // 구운 조명이 있는 view의 노출 배율이다(없으면 0). 0보다 크면 AO 자리에 간접 조도가 있다.
    float irradianceExposure = 0.0f;
    // 구운 그림자 채널 넷을 담는 단어가 화소마다 더 있는가다.
    bool staticShadow = false;
};

// 속성표의 closure 열과, 열이 화면 폭을 넘어 나눈 묶음의 수다.
struct LayeredVisualizeTable {
    uint32 columns = 1;
    uint32 blocks = 1;
};

// 색 표본이다. 첫 배치는 StorageKind만 쓴다.
struct LayeredVisualizeLegend {
    uint32 firstKind = 0;
    uint32 count = 0;
};

ROCKS_RENDERER_API LayeredVisualizeTable MakeLayeredVisualizeTable(IntVec2 size,
                                                                   uint32 closures) noexcept;

ROCKS_RENDERER_API LayeredVisualizeLegend MakeLayeredVisualizeLegend(
    LayeredVisualization mode, const LayeredVisualizeStorage& storage) noexcept;

// 종류의 이름, 저장 방식, 색 표본의 뜻이나 표의 줄 이름을 더한다(Docs/Design/LayeredSurface 13장).
// 자리는 Shared/LayeredVisualizeLayout.h다. 더한 줄 수를 준다.
//
// 사용 예:
//   PostCanvasText labels;
//   (void)AddLayeredVisualizationLabels(labels, mode, targetSize, storage);
ROCKS_RENDERER_API uint32
AddLayeredVisualizationLabels(PostCanvasText& canvas, LayeredVisualization mode, IntVec2 size,
                              const LayeredVisualizeStorage& storage) noexcept;

} // namespace rocks::render
