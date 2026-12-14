#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::editor {

// 여백 넷이다(왼쪽·위·오른쪽·아래 — UE FMargin 순서).
struct GraphMargin {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

// 그래프 노드 기본 시각의 모양 값이다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V13·NG5b4 GD-V31–35).
// UE 값 그대로인 것(글꼴·여백·핀 그림 크기·비활성 배율)과 평면 모양으로 새로 정한 것(본문·테두리·
// 제목 색 배율·아래 줄·말풍선 — 그라데이션·흐린 그림자 없음)이 있다. 단위는 그래프 좌표(1:1에서
// 패널 1단위)다.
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
    // 흐린 그림자 크기다(UE Graph.Node.ShadowSize 12 — 평면 모양 기본은 0, 0이면 그리지 않는다,
    // GD-V32).
    float shadowSize = 0.0f;

    // 비활성 배율(UE SGraphNode 644·658행): 제목색 ×(0.5, 0.5, 0.5, 0.4), 본문 알파 ×0.5.
    LinearColor disabledTitleColorScale{0.5f, 0.5f, 0.5f, 0.4f};
    float disabledBodyAlpha = 0.5f;
    // 비활성 띠 색이다(UE 줄무늬 그림 색 — 줄무늬 대신 단색).
    LinearColor disabledBannerColor{0.5f, 0.5f, 0.5f, 0.3f};

    // 평면 본문(GD-V31): 반경, 불투명 단색(sRGB #2B2B2B), 테두리 색(sRGB #111111)·두께.
    float bodyCornerRadius = 4.0f;
    LinearColor bodyColor{0.0242f, 0.0242f, 0.0242f, 1.0f};
    LinearColor bodyBorderColor{0.0056f, 0.0056f, 0.0056f, 1.0f};
    float bodyBorderWidth = 1.0f;
    // 제목 칸은 도메인 제목색 RGB에 이 배율을 곱한 단색이다(흰 제목 글자와 대비 — GD-V31).
    float titleColorScale = 0.35f;
    // 근사(GD-V13 — UE 그림 값 미확인): 그림자 색, 빈 핀 고리 두께, 고급 화살표 줄 높이.
    LinearColor shadowColor{0.0f, 0.0f, 0.0f, 0.5f};
    float disconnectedRingThickness = 1.5f;
    float advancedArrowHeight = 16.0f;
    // 오류 줄(sRGB #B83A2E·흰 글자)과 경고 줄(sRGB #D9A400·sRGB #1A1A1A 글자 — 노랑 위 흰 글자는
    // 대비가 낮다)이다(GD-V34).
    LinearColor errorRowColor{0.4793f, 0.0423f, 0.0273f, 1.0f};
    LinearColor errorTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    LinearColor warningRowColor{0.6935f, 0.3712f, 0.0f, 1.0f};
    LinearColor warningTextColor{0.0103f, 0.0103f, 0.0103f, 1.0f};
    // 말풍선(GD-V35): 바탕(sRGB #3A3A3A)·테두리(sRGB #555555)·글자색(sRGB #E6E6E6), 테두리 두께,
    // 안쪽 여백, 노드와의 간격, 반경.
    LinearColor bubbleColor{0.0423f, 0.0423f, 0.0423f, 1.0f};
    LinearColor bubbleBorderColor{0.0908f, 0.0908f, 0.0908f, 1.0f};
    LinearColor bubbleTextColor{0.7913f, 0.7913f, 0.7913f, 1.0f};
    float bubbleBorderWidth = 1.0f;
    float bubblePadding = 4.0f;
    float bubbleGap = 4.0f;
    float bubbleCornerRadius = 4.0f;
    // 고급 화살표 삼각형 한 변 길이다.
    float advancedArrowGlyphSize = 8.0f;
    // 오류 줄 글자 둘레 여백이다(UE ErrorReporting 위젯 여백 근사).
    GraphMargin issuePadding{6.0f, 2.0f, 6.0f, 2.0f};
    // 데이터 핀 원 지름이다(그림 상자 높이 11 − 1 — 원은 연결선 끝점 쪽 가장자리에 붙는다,
    // GD-V33). UE VariantA 원 옆 작은 화살표는 그리지 않는다.
    float dataPinDiameter = 10.0f;
    // 선택 테두리(NG5c): 본문 바깥 간격·두께(그래프 단위)와 색(UE 선택 그림의 주황 sRGB 238·170·0 —
    // BlackGlass_ExitNode_ShadowSelected.png, 선형 값).
    float selectionOutlineGap = 2.0f;
    float selectionOutlineWidth = 2.0f;
    LinearColor selectionColor{0.854993f, 0.401978f, 0.0f, 1.0f};

    // 핀 값 편집기(Docs/Design/NodeGraph 11.4.7절 GD-V53·GD-V54 — UE SGraphPinNum SNumericEntryBox
    // MinDesiredValueWidth 18·원하는 폭 64·최대 400, SGraphPin SWrapBox PreferredSize 150,
    // SGraphPinEnum 폭 150): 수·글 칸 폭 최소·원하는·최대, 이름 + 간격 + 편집기가 넘으면 편집기를
    // 이름 아래로 내리는 폭, 내린 줄과 이름 줄 사이 간격, Enum 칸 폭, 색 견본 크기(테두리 1은 색
    // 선택기 버튼이 두른다).
    float pinValueMinWidth = 18.0f;
    float pinValueDesiredWidth = 64.0f;
    float pinValueWrapWidth = 150.0f;
    float pinValueMaxWidth = 400.0f;
    float pinValueWrapGap = 2.0f;
    float pinValueEnumWidth = 150.0f;
    Vec2 pinValueSwatchSize{16.0f, 16.0f};
    // 핀 값 글 칸 안쪽 여백이다(왼쪽·위·오른쪽·아래 — 테마 "NormalEditableTextBox"의 (8, 3, 8, 4)는
    // 노드 안에서 넓어 줄인다, 나머지 모양은 테마 그대로).
    Vec4 pinValueTextPadding{3.0f, 1.0f, 3.0f, 1.0f};
};

} // namespace rocks::editor
