#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::editor {

// 여백 넷이다(왼쪽·위·오른쪽·아래 — UE FMargin 순서).
struct GraphMargin {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

// 그래프 노드 기본 시각의 모양 값이다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V13). UE 값 그대로인
// 것(글꼴·여백·핀 그림 크기·비활성 배율)과 UE 그림에서만 알 수 있어 근사로 둔 것(반경·본문 색·
// 그림자 색·고리 두께·화살표 높이)이 있다. 단위는 그래프 좌표(1:1에서 패널 1단위)다.
//
// 사용 예:
//   GraphNodeStyle style;
//   style.bodyCornerRadius = 4;
//   canvas->SetNodeStyle(style);
struct GraphNodeStyle {
    // 제목 Bold 10·핀 이름 Regular 9(UE Graph.Node.NodeTitle·PinName).
    ui::FontStyle titleFont{ui::Typeface::Bold, 10.0f};
    ui::FontStyle pinFont{ui::Typeface::Regular, 9.0f};

    // 글자색(UE GetNodeTitleTextColor·SGraphPin::GetPinTextColor): 흰색, 비활성이면 제목 알파
    // ×0.3·핀 이름 (1, 1, 1, 0.5), 고아 핀 이름은 빨강(비활성이면 알파 0.25).
    LinearColor titleTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    float disabledTitleTextAlpha = 0.3f;
    LinearColor pinTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    float disabledPinTextAlpha = 0.5f;
    float disabledOrphanPinTextAlpha = 0.25f;
    // 비활성 핀 그림 알파 배율이다(UE SGraphPin 1197–1199행).
    float disabledPinIconAlpha = 0.5f;

    // 여백(UE SGraphNode TitleBorderMargin, GraphEditorSettings 핀 slot 여백).
    GraphMargin titlePadding{10.0f, 5.0f, 30.0f, 3.0f};
    GraphMargin inputPinPadding{10.0f, 4.0f, 10.0f, 4.0f};
    GraphMargin outputPinPadding{10.0f, 4.0f, 10.0f, 4.0f};
    // 핀 위젯 안쪽 여백이다(UE SGraphPin SBorder 두 겹 기본 padding 2 + 2).
    float pinWidgetInset = 4.0f;
    // 핀 그림–이름 간격이다(UE SideToSideMargin — 이름 없는 핀도 남는다).
    float pinLabelGap = 5.0f;
    // 핀 영역 위아래 여백이다(UE SGraphNode 1117행).
    float pinAreaVerticalPadding = 3.0f;
    // 비활성 띠 좌우 여백(UE 993행), 고급 화살표 줄 여백(UE 1176행).
    float bannerHorizontalPadding = 2.0f;
    GraphMargin advancedArrowPadding{3.0f, 0.0f, 3.0f, 3.0f};

    // 핀 그림 크기다(UE 기본 DataPinStyle VariantA 15×11, 흐름 12×16).
    Vec2 dataPinIconSize{15.0f, 11.0f};
    Vec2 flowPinIconSize{12.0f, 16.0f};
    // 그림자 크기다(UE Graph.Node.ShadowSize 12×12).
    float shadowSize = 12.0f;

    // 비활성 배율(UE SGraphNode 644·658행): 제목색 ×(0.5, 0.5, 0.5, 0.4), 본문 알파 ×0.5.
    LinearColor disabledTitleColorScale{0.5f, 0.5f, 0.5f, 0.4f};
    float disabledBodyAlpha = 0.5f;
    // 비활성 띠 색이다(UE 줄무늬 그림 색 — 줄무늬 대신 단색).
    LinearColor disabledBannerColor{0.5f, 0.5f, 0.5f, 0.3f};

    // 근사(GD-V13 — UE 그림 값 미확인).
    float bodyCornerRadius = 6.0f;
    LinearColor bodyColor{0.08f, 0.08f, 0.08f, 0.92f};
    LinearColor shadowColor{0.0f, 0.0f, 0.0f, 0.5f};
    float disconnectedRingThickness = 1.5f;
    float advancedArrowHeight = 16.0f;
    // 제목 색 칸은 왼쪽 제목색에서 오른쪽 이 알파 배율로 옅어진다(UE color spill 그림 근사).
    float titleSpillEndAlpha = 0.15f;
    // 오류·경고 줄 바탕(UE ErrorReporting 빨강·노랑 근사)과 글자색이다.
    LinearColor errorRowColor{0.6f, 0.05f, 0.05f, 1.0f};
    LinearColor warningRowColor{0.75f, 0.55f, 0.0f, 1.0f};
    LinearColor issueTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    // 말풍선(UE SCommentBubble 근사): 바탕·글자색, 안쪽 여백, 노드와의 간격, 반경.
    LinearColor bubbleColor{0.9f, 0.9f, 0.9f, 0.9f};
    LinearColor bubbleTextColor{0.05f, 0.05f, 0.05f, 1.0f};
    float bubblePadding = 4.0f;
    float bubbleGap = 4.0f;
    float bubbleCornerRadius = 4.0f;
    // 고급 화살표 삼각형 한 변 길이다.
    float advancedArrowGlyphSize = 8.0f;
    // 오류 줄 글자 둘레 여백이다(UE ErrorReporting 위젯 여백 근사).
    GraphMargin issuePadding{6.0f, 2.0f, 6.0f, 2.0f};
    // 데이터 핀 그림의 화살표 폭·높이다(원 오른쪽 — UE VariantA 그림 근사).
    Vec2 dataPinArrowSize{3.0f, 5.0f};
    // 선택 테두리(NG5c): 본문 바깥 간격·두께(그래프 단위)와 색(UE 선택 그림의 주황 sRGB 238·170·0 —
    // BlackGlass_ExitNode_ShadowSelected.png, 선형 값).
    float selectionOutlineGap = 2.0f;
    float selectionOutlineWidth = 2.0f;
    LinearColor selectionColor{0.854993f, 0.401978f, 0.0f, 1.0f};
};

} // namespace rocks::editor
