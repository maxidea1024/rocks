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

// 그래프 노드 기본 시각의 모양 값이다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V13·NG5b4 GD-V31–35,
// 11.4.10절 ME0 — Docs/Design/MaterialEditor 3장 MEG1–MEG8). UE 값 그대로인 것(핀 그림 상자·비활성
// 배율·핀 값 폭)과 정돈한 평면 모양(열 바탕 둘·제목 단색과 위 띠·고리 핀·하늘색 선택 — 그라데이션·
// 흐린 그림자 없음)이 있다. 색은 선형 값이고 주석은 sRGB다. 단위는 그래프 좌표(1:1에서 패널
// 1단위)다.
//
// 사용 예:
//   GraphNodeStyle style;
//   style.bodyCornerRadius = 4;
//   canvas->SetNodeStyle(style);
struct GraphNodeStyle {
    // 제목 Regular 13·핀 이름 Regular 12(MEG3·MEG4 — UE Bold 10·Regular 9보다 크게).
    ui::FontStyle titleFont{ui::Typeface::Regular, 13.0f};
    ui::FontStyle pinFont{ui::Typeface::Regular, 12.0f};

    // 글자색: 제목 sRGB #C8C8C8·핀 이름 #C4C4C4(MEG3·MEG4). 비활성이면 제목 알파 ×0.3·핀 이름
    // 알파 0.5(UE GetNodeTitleTextColor·SGraphPin::GetPinTextColor), 고아 핀 이름은 빨강(비활성이면
    // 알파 0.25).
    LinearColor titleTextColor{0.5776f, 0.5776f, 0.5776f, 1.0f};
    float disabledTitleTextAlpha = 0.3f;
    // 제목 아래 설명 줄이다(11.4.2절 GD-V146 — UE는 Italic 9, 알파 0.5). 색은 제목 글자색에 이
    // 알파를 곱한다.
    ui::FontStyle titleDetailsFont{ui::Typeface::Regular, 11.0f};
    float titleDetailsTextAlpha = 0.6f;
    LinearColor pinTextColor{0.552f, 0.552f, 0.552f, 1.0f};
    float disabledPinTextAlpha = 0.5f;
    float disabledOrphanPinTextAlpha = 0.25f;
    // 쓰이지 않는 핀(GraphNodePinContent::inactive)의 그림·이름 색이다(sRGB #5A5A5A). UE
    // InactivePinColor 0.05(#3F3F3F)는 거의 검은 UE 본문에서 읽히는 값이고, 우리 본문 #363636
    // 위에서는 묻혀서 같은 대비로 올렸다(Docs/Design/MaterialEditor 8.2절 MEP4).
    LinearColor inactivePinColor{0.1022f, 0.1022f, 0.1022f, 1.0f};
    // 비활성 핀 그림 알파 배율이다(UE SGraphPin 1197–1199행).
    float disabledPinIconAlpha = 0.5f;

    // 여백(MEG3·MEG4): 제목 10 넷(글자 위아래 10 — 13pt에서 제목 줄 약 36), 핀 slot 좌우
    // 8·위아래 0(줄 높이는 pinRowMinHeight와 위젯 높이 중 큰 값이고 위젯은 줄 세로 가운데라 위아래
    // 간격은 최소 높이가 만든다 — 11.4.10절).
    GraphMargin titlePadding{10.0f, 10.0f, 10.0f, 10.0f};
    GraphMargin inputPinPadding{8.0f, 0.0f, 8.0f, 0.0f};
    GraphMargin outputPinPadding{8.0f, 0.0f, 8.0f, 0.0f};
    // 핀 위젯 안쪽 여백이다(UE SGraphPin SBorder 두 겹 기본 padding 2 + 2).
    float pinWidgetInset = 4.0f;
    // 핀 그림–이름 간격이고 이름–편집기 간격이다(MEG4 — 이름 없는 핀도 남는다).
    float pinLabelGap = 6.0f;
    // 핀 영역 위아래 여백이다(UE SGraphNode 1117행).
    float pinAreaVerticalPadding = 3.0f;
    // 비활성 띠 좌우 여백(UE 993행), 고급 화살표 줄 여백(UE 1176행).
    float bannerHorizontalPadding = 2.0f;
    GraphMargin advancedArrowPadding{3.0f, 0.0f, 3.0f, 3.0f};
    // 핀 줄 최소 높이다(MEG4 — 값 편집기가 더 높거나 내린 줄이면 그만큼 높다).
    float pinRowMinHeight = 24.0f;

    // 핀 그림 상자다(GraphView 핀 아이콘 크기 — 11.4.10절 ME0b): 데이터 고리 바깥 지름 11×11,
    // 흐름 9×12(MEG4 — UE 12×16과 같은 비율).
    Vec2 dataPinIconSize{11.0f, 11.0f};
    Vec2 flowPinIconSize{9.0f, 12.0f};
    // 흐린 그림자 크기다(UE Graph.Node.ShadowSize 12 — 평면 모양 기본은 0, 0이면 그리지 않는다,
    // GD-V32).
    float shadowSize = 0.0f;

    // 비활성 본문 알파 배율이다(UE SGraphNode 658행 — 제목 칸·열 바탕·구분선에도 같은 배율, 제목
    // 띠는 disabledTitleTextAlpha).
    float disabledBodyAlpha = 0.5f;
    // 비활성 띠 색이다(UE 줄무늬 그림 색 — 줄무늬 대신 단색).
    LinearColor disabledBannerColor{0.5f, 0.5f, 0.5f, 0.3f};

    // 평면 본문(MEG2): 반경, 입력 열 바탕(sRGB #363636 — 노드 전체 바탕이기도 하다), 출력 열 바탕
    // (#2C2C2C), 열 구분선(#222222)·두께, 테두리(#191919)·두께, 최소 폭.
    float bodyCornerRadius = 4.0f;
    LinearColor bodyColor{0.0369f, 0.0369f, 0.0369f, 1.0f};
    LinearColor outputColumnColor{0.0252f, 0.0252f, 0.0252f, 1.0f};
    LinearColor columnDividerColor{0.016f, 0.016f, 0.016f, 1.0f};
    float columnDividerWidth = 1.0f;
    LinearColor bodyBorderColor{0.0097f, 0.0097f, 0.0097f, 1.0f};
    float bodyBorderWidth = 1.0f;
    float minNodeWidth = 120.0f;
    // 제목 줄(MEG3): 단색 바탕(sRGB #363636), 아래 구분선(#222222)·두께, 위 가장자리 도메인
    // 제목색 띠 높이.
    LinearColor titleBackgroundColor{0.0369f, 0.0369f, 0.0369f, 1.0f};
    LinearColor titleDividerColor{0.016f, 0.016f, 0.016f, 1.0f};
    float titleDividerWidth = 1.0f;
    float titleStripeHeight = 2.0f;
    // 제목 오른쪽의 접는 화살표다(11.4.17절 GD-V142): 단추 크기, 제목 글자와의 최소 간격, 노드
    // 오른쪽 가장자리와의 간격이다. 아이콘 크기와 바탕은 고급 화살표와 같다. 눈 단추도 같은
    // 크기다.
    float titleButtonSize = 20.0f;
    float titleButtonGap = 8.0f;
    float titleButtonMargin = 6.0f;
    // 하위 그래프 안에 진단이 있다는 제목 줄 그림의 크기다(11.4.20절 GD-V159). 색은
    // errorRowColor·warningRowColor이고, 자리는 제목 단추 하나만큼이다.
    float nestedIssueIconSize = 14.0f;
    // 핀을 더하는 단추의 그림 크기다(11.4.18절 — UE Icons.PlusCircle). 글자는 핀 이름과 같다.
    float addPinIconSize = 11.0f;
    // 안쪽 핀(11.4.19절 — UE SConvertInnerPin)의 부품 간격, 칸의 위아래 여백, 연결선이 지나는 폭(열
    // 하나)이다. 그림은 핀 그림과 같다.
    float innerPinGap = 5.0f;
    float innerPinPadding = 1.0f;
    float innerWireSpace = 30.0f;
    // 미리보기로 보고 있는 노드의 제목 바탕(sRGB #1D5C8F)과 글자색이다(11.4.17절 GD-V144). UE
    // PreviewNodeTitleColor는 순수한 파랑(0, 0, 1)이라 어두운 바탕에서 튀므로 옮기지 않았다.
    LinearColor previewedTitleColor{0.0123f, 0.1070f, 0.2747f, 1.0f};
    LinearColor previewedTitleTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    // 근사(GD-V13 — UE 그림 값 미확인): 그림자 색, 고급 화살표 줄 높이.
    LinearColor shadowColor{0.0f, 0.0f, 0.0f, 0.5f};
    float advancedArrowHeight = 16.0f;
    // 오류 줄(sRGB #B83A2E·흰 글자)과 경고 줄(sRGB #D9A400·sRGB #1A1A1A 글자 — 노랑 위 흰 글자는
    // 대비가 낮다)이다(GD-V34). 줄 높이·글꼴·앞 아이콘 크기는 MEG8이다.
    LinearColor errorRowColor{0.4793f, 0.0423f, 0.0273f, 1.0f};
    LinearColor errorTextColor{1.0f, 1.0f, 1.0f, 1.0f};
    LinearColor warningRowColor{0.6935f, 0.3712f, 0.0f, 1.0f};
    LinearColor warningTextColor{0.0103f, 0.0103f, 0.0103f, 1.0f};
    float issueRowHeight = 20.0f;
    ui::FontStyle issueFont{ui::Typeface::Regular, 11.0f};
    float issueIconSize = 12.0f;
    // 말풍선(MEG8): 바탕(sRGB #2A2A2A)·테두리(#3A3A3A)·글자색(#C8C8C8), 글꼴, 테두리 두께, 안쪽
    // 여백, 노드와의 간격, 반경.
    LinearColor bubbleColor{0.0232f, 0.0232f, 0.0232f, 1.0f};
    LinearColor bubbleBorderColor{0.0423f, 0.0423f, 0.0423f, 1.0f};
    LinearColor bubbleTextColor{0.5776f, 0.5776f, 0.5776f, 1.0f};
    ui::FontStyle bubbleFont{ui::Typeface::Regular, 11.0f};
    float bubbleBorderWidth = 1.0f;
    float bubblePadding = 4.0f;
    float bubbleGap = 4.0f;
    float bubbleCornerRadius = 4.0f;
    // 고급 화살표 chevron 아이콘 크기다(UE Icons.ChevronDown 16 — 11.4.10절 ME0b).
    float advancedArrowIconSize = 16.0f;
    // 고급 화살표 줄 단추 바탕이다(11.4.11절 ME0c — UE Graph.Node.AdvancedView): 올렸을 때
    // DarkerColor, 눌렀을 때 BrighterColor, 반경은 RoundedSelection_16x 모서리(그림을 재면 2 px).
    LinearColor advancedArrowHoverColor{0.8f, 0.8f, 0.8f, 0.4f};
    LinearColor advancedArrowPressedColor{1.0f, 1.0f, 1.0f, 0.4f};
    float advancedArrowHoverRadius = 2.0f;
    // 바탕이 깔린 동안의 chevron 색이다(UE chevron은 늘 흰색 — 평소 Rocks는 핀 글자색으로
    // 낮추지만 밝은 바탕 위에서는 묻히므로 흰색으로 올린다).
    LinearColor advancedArrowActiveIconColor{1.0f, 1.0f, 1.0f, 1.0f};
    // 오류 줄 글자 둘레 여백이다(UE ErrorReporting 위젯 여백 근사).
    GraphMargin issuePadding{6.0f, 2.0f, 6.0f, 2.0f};
    // 선택 테두리(MEG6): 본문 바깥 간격·두께(그래프 단위)와 색(sRGB #44C0FF).
    float selectionOutlineGap = 1.0f;
    float selectionOutlineWidth = 2.0f;
    LinearColor selectionColor{0.057805f, 0.527115f, 1.0f, 1.0f};
    // hover 테두리(MEG6 — 포인터가 노드 위, 선택 테두리가 있으면 그것만): 색(sRGB #5A5A5A)·두께.
    LinearColor hoverOutlineColor{0.1022f, 0.1022f, 0.1022f, 1.0f};
    float hoverOutlineWidth = 1.0f;
    // 테두리 노드(11.4.23절 GD-V168)다: 끌어 잇는 테두리의 폭과 색(sRGB #484848), 올렸을 때의
    // 색(#7A7A7A), 본문의 안쪽 여백과 최소 폭, 본문 모서리의 최소 반지름이다. 본문의 모서리는 바깥
    // 모서리에서 테두리의 폭을 뺀 것이다.
    float borderNodeWidth = 12.0f;
    LinearColor borderNodeColor{0.0648f, 0.0648f, 0.0648f, 1.0f};
    LinearColor borderNodeHoverColor{0.1946f, 0.1946f, 0.1946f, 1.0f};
    GraphMargin borderNodePadding{10.0f, 6.0f, 10.0f, 6.0f};
    float borderNodeMinWidth = 48.0f;
    float borderNodeInnerRadius = 2.0f;
    // 제목 앞 아이콘의 크기다.
    float nodeIconSize = 16.0f;
    // 연결 노드(11.4.23절 GD-V169)다: 원의 크기와 바탕색(sRGB #484848), 구석에 겹치는 작은 그림의
    // 크기다. 아이콘은 원과 같은 크기의 그림이다.
    Vec2 linkNodeSize{25.0f, 25.0f};
    LinearColor linkNodeColor{0.0648f, 0.0648f, 0.0648f, 1.0f};
    float linkBadgeSize = 10.0f;
    // 작은 그림이 원의 상자 밖으로 나가는 만큼과, 그 뒤에 까는 바탕 원의 여백이다.
    float linkBadgeOverhang = 3.0f;
    float linkBadgePadding = 1.0f;
    // 도는 노드의 색(11.4.24절 GD-V178 — sRGB #E08A2E)이다. 고르기의 하늘색과 다르다. 본문은 글자가
    // 읽히게 어두운 값(#5A3C1E)을 쓴다. 연결 노드의 진행은 원 밖의 호다: 원과의 간격과 두께.
    LinearColor activityColor{0.7454f, 0.2542f, 0.0273f, 1.0f};
    LinearColor activityBodyColor{0.1022f, 0.0452f, 0.0130f, 1.0f};
    float linkProgressGap = 1.0f;
    float linkProgressWidth = 2.0f;
    // 연결할 수 없는 노드 전체를 흐리게 하는 알파 배율이다(테두리 노드 — 핀의 그림이 없다).
    float dimmedNodeAlpha = 0.35f;
    // 재경유 점 노드의 크기다(11.4.15절 GD-V121 — UE SGraphNodeKnot NodeSpacerSize). 점은 가운데다.
    Vec2 rerouteSize{42.0f, 24.0f};
    // 포인터가 올라간 핀과 표시한 핀(11.4.15절 GD-V129)의 바탕이다(UE Graph.Pin.BackgroundHovered).
    // 핀 위젯 상자를 칠한다. 재경유 점은 그림보다 pinCueRadius만큼 큰 원이다.
    LinearColor hoveredPinColor{1.0f, 1.0f, 1.0f, 0.12f};
    LinearColor markedPinColor{1.0f, 1.0f, 1.0f, 0.24f};
    float pinCueRadius = 3.0f;

    // 핀 값 편집기(Docs/Design/NodeGraph 11.4.7절 GD-V53·GD-V54 — UE SGraphPinNum SNumericEntryBox
    // MinDesiredValueWidth 18·원하는 폭 64·최대 400, SGraphPin SWrapBox PreferredSize 150,
    // SGraphPinEnum 폭 150): 수·글 칸 폭 최소·원하는·최대, 이름 + 간격 + 편집기가 넘으면 편집기를
    // 이름 아래로 내리는 폭, 내린 줄과 이름 줄 사이 간격, Enum 칸 폭, 색 견본 크기(MEG5 — 테두리
    // 1은 색 선택기 버튼이 두른다).
    float pinValueMinWidth = 18.0f;
    float pinValueDesiredWidth = 64.0f;
    float pinValueWrapWidth = 150.0f;
    float pinValueMaxWidth = 400.0f;
    float pinValueWrapGap = 2.0f;
    float pinValueEnumWidth = 150.0f;
    float pinValueAssetWidth = 150.0f;
    Vec2 pinValueSwatchSize{14.0f, 14.0f};
    // 핀 값 글 칸 안쪽 여백이다(왼쪽·위·오른쪽·아래 — 테마 "NormalEditableTextBox"의 (8, 3, 8, 4)는
    // 노드 안에서 넓어 줄인다). 벡터 성분 칸 글자 시작은 테마 VectorInputBox 값(축 색 막대 뒤
    // 간격 — 11.4.10절 ME0b)이 정한다.
    Vec4 pinValueTextPadding{3.0f, 1.0f, 3.0f, 1.0f};
    // 핀 값 칸 모양(MEG5): 바탕(sRGB #262626)·테두리(#1A1A1A — 두께 1)·반경과 글꼴이다. 테마
    // "NormalEditableTextBox"의 보통·올림·읽기 전용 바탕과 모든 상태의 반경을 바꾸고 초점 외곽선
    // 색은 테마 그대로 둔다.
    LinearColor pinValueBackgroundColor{0.0194f, 0.0194f, 0.0194f, 1.0f};
    LinearColor pinValueBorderColor{0.0103f, 0.0103f, 0.0103f, 1.0f};
    float pinValueCornerRadius = 3.0f;
    ui::FontStyle pinValueFont{ui::Typeface::Regular, 11.0f};
};

} // namespace rocks::editor
