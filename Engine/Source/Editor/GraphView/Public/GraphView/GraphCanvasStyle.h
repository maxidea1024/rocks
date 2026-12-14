#pragma once

#include <Core/Math/Color.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

// 그래프 캔버스 그리기 값이다(Docs/Design/NodeGraph 11.4절 GD-V5). 격자 색은 UE 기본값(UE
// UEditorStyleSettings RegularColor·RuleColor·CenterColor — 선형, 사용자 설정)이다. 배경은 UE가
// 타일 그림(Graph.Panel.SolidBackground)인데 그림 파일이 로컬 UE 클론에 없어 테마 색 칸으로 채운다
// (값을 확인하면 맞춘다). 사용자 설정 연결은 NG6이다.
//
// 사용 예:
//   GraphCanvasStyle style;
//   style.ruleLine = {0.02f, 0.02f, 0.02f, 1.0f};
//   canvas->SetStyle(style);
struct GraphCanvasStyle {
    ui::ThemeSlot background = ui::ThemeSlot::Panel;
    LinearColor regularLine{0.024f, 0.024f, 0.024f, 1.0f};
    LinearColor ruleLine{0.010f, 0.010f, 0.010f, 1.0f};
    LinearColor originLine{0.005f, 0.005f, 0.005f, 1.0f};
    // 격자선 두께(패널 px)다(UE MakeLines 기본 1).
    float gridLineThickness = 1.0f;
    // 격자를 그리는지다(UE bUseGrid).
    bool showGrid = true;
};

} // namespace rocks::editor
