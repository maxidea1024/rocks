#pragma once

#include <Core/Math/Color.h>

namespace rocks::editor {

// 그래프 캔버스 그리기 값이다(Docs/Design/NodeGraph 11.4절 GD-V5, 11.4.10절 ME0 —
// Docs/Design/MaterialEditor 3장 MEG1). 색은 선형 값이고 주석은 sRGB다. 바탕은 고정 색이다(UE
// Graph.Panel.SolidBackground도 테마 색이 아니라 고정 그림). 격자선은 가까이 봐야 보이는 정도로
// 어둡다. 사용자 설정 연결은 편집기 설정 체계가 화면 설정을 다룰 때다.
//
// 사용 예:
//   GraphCanvasStyle style;
//   style.ruleLine = {0.02f, 0.02f, 0.02f, 1.0f};
//   canvas->SetStyle(style);
struct GraphCanvasStyle {
    // 바탕 sRGB #141414.
    LinearColor background{0.007f, 0.007f, 0.007f, 1.0f};
    // 격자선: 일반 sRGB #1A1A1A, 규칙(8칸마다) #202020, 원점 #262626.
    LinearColor regularLine{0.0103f, 0.0103f, 0.0103f, 1.0f};
    LinearColor ruleLine{0.0144f, 0.0144f, 0.0144f, 1.0f};
    LinearColor originLine{0.0194f, 0.0194f, 0.0194f, 1.0f};
    // 격자선 두께(패널 px)다(UE MakeLines 기본 1).
    float gridLineThickness = 1.0f;
    // 격자를 그리는지다(UE bUseGrid).
    bool showGrid = true;
};

} // namespace rocks::editor
